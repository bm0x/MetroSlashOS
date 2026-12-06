#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <SD.h>
#include <ArduinoJson.h>
#include <Waveshare7HAL.h>
#include "freertos/idf_additions.h"
#include "net_services.h"
#include <vector>

// ============================================================================
// MetroNet Engine v1.5 — Streaming HTML / XML / RSS / JSON Parser + MicroSD Cache
// ============================================================================
// Streams arbitrary-size HTTP/HTTPS responses into MicroSD (/web/cache/page.raw)
// or PSRAM fallback, then parses semantic blocks (headings, paragraphs, clickable
// links, RSS/XML items, JSON) on demand with tiny SRAM footprint (< 2 KB buffer).
// ============================================================================

enum class WebBlockType : uint8_t {
  HEADING = 0,
  PARAGRAPH,
  LIST_ITEM,
  LINK,
  META
};

struct WebBlock {
  WebBlockType type;
  String text;
  String href; // Resolved absolute URL for LINK blocks
};

struct WebBookmark {
  String name;
  String url;
};

namespace WebEngine {

inline SemaphoreHandle_t g_mutex = nullptr;
inline volatile bool g_loading = false;
inline volatile bool g_dirty = false;

inline String g_currentUrl = "sd:///web/saved/bienvenida.html";
inline String g_pageTitle  = "MetroNet Engine v1.5";
inline String g_pageStats  = "Listo · Parser HTML/XML/RSS + MicroSD";
inline std::vector<WebBlock> g_blocks;
inline std::vector<String>   g_history;
inline std::vector<WebBookmark> g_bookmarks;
inline std::vector<String>   g_sdFiles;

inline void ensureMutex() {
  if (!g_mutex) g_mutex = xSemaphoreCreateMutex();
}

inline void ensureSDDirs() {
  if (!BoardHAL::g_state.sd_ok) return;
  if (!SD.exists("/web")) SD.mkdir("/web");
  if (!SD.exists("/web/cache")) SD.mkdir("/web/cache");
  if (!SD.exists("/web/saved")) SD.mkdir("/web/saved");
}

inline String decodeEntities(String s) {
  s.replace("&nbsp;", " ");   s.replace("&amp;", "&");
  s.replace("&quot;", "\"");  s.replace("&#39;", "'");
  s.replace("&#x27;", "'");   s.replace("&apos;", "'");
  s.replace("&lt;", "<");     s.replace("&gt;", ">");
  s.replace("&mdash;", "-");  s.replace("&ndash;", "-");
  s.replace("&laquo;", "\""); s.replace("&raquo;", "\"");
  s.replace("&aacute;", "á"); s.replace("&eacute;", "é");
  s.replace("&iacute;", "í"); s.replace("&oacute;", "ó");
  s.replace("&uacute;", "ú"); s.replace("&ntilde;", "ñ");
  s.replace("&Aacute;", "Á"); s.replace("&Eacute;", "É");
  s.replace("&Iacute;", "Í"); s.replace("&Oacute;", "Ó");
  s.replace("&Uacute;", "Ú"); s.replace("&Ntilde;", "Ñ");
  s.replace("&iquest;", "¿"); s.replace("&iexcl;", "¡");
  return s;
}

inline String urlEncode(const String& str) {
  String out;
  for (size_t i = 0; i < str.length(); i++) {
    char c = str[i];
    if (isalnum((unsigned char)c) || c == '-' || c == '_' || c == '.' || c == '~') {
      out += c;
    } else if (c == ' ') {
      out += '+';
    } else {
      char buf[4];
      snprintf(buf, sizeof(buf), "%%%02X", (unsigned char)c);
      out += buf;
    }
  }
  return out;
}

inline String resolveUrl(const String& baseUrl, String href) {
  href.trim();
  if (href.length() == 0) return "";
  if (href.startsWith("javascript:") || href.startsWith("mailto:") || href.startsWith("#")) return "";
  if (href.startsWith("http://") || href.startsWith("https://") || href.startsWith("sd://")) return href;
  if (href.startsWith("//")) return "https:" + href;

  // Handle DuckDuckGo Lite redirect URLs (/l/?uddg=https%3A%2F%2F...)
  int uddgPos = href.indexOf("uddg=");
  if (uddgPos >= 0) {
    String enc = href.substring(uddgPos + 5);
    int amp = enc.indexOf('&');
    if (amp > 0) enc = enc.substring(0, amp);
    String dec;
    for (size_t i = 0; i < enc.length(); i++) {
      if (enc[i] == '%' && i + 2 < enc.length()) {
        char hex[3] = {enc[i+1], enc[i+2], 0};
        dec += (char)strtol(hex, nullptr, 16);
        i += 2;
      } else if (enc[i] == '+') {
        dec += ' ';
      } else {
        dec += enc[i];
      }
    }
    if (dec.startsWith("http://") || dec.startsWith("https://")) return dec;
  }

  // Extract scheme://host from baseUrl
  int schemeEnd = baseUrl.indexOf("://");
  if (schemeEnd < 0) return href;
  int hostEnd = baseUrl.indexOf('/', schemeEnd + 3);
  String origin = (hostEnd > 0) ? baseUrl.substring(0, hostEnd) : baseUrl;

  if (href.startsWith("/")) return origin + href;
  int lastSlash = baseUrl.lastIndexOf('/');
  if (lastSlash > schemeEnd + 2) return baseUrl.substring(0, lastSlash + 1) + href;
  return origin + "/" + href;
}

inline String extractAttr(const String& tagRaw, const char* attrName) {
  String lower = tagRaw;
  lower.toLowerCase();
  String key = String(attrName) + "=";
  int pos = lower.indexOf(key);
  if (pos < 0) return "";
  int start = pos + key.length();
  while (start < (int)tagRaw.length() && tagRaw[start] == ' ') start++;
  if (start >= (int)tagRaw.length()) return "";
  char quote = tagRaw[start];
  if (quote == '"' || quote == '\'') {
    int end = tagRaw.indexOf(quote, start + 1);
    if (end > start) return tagRaw.substring(start + 1, end);
  } else {
    int end = start;
    while (end < (int)tagRaw.length() && tagRaw[end] != ' ' && tagRaw[end] != '>') end++;
    return tagRaw.substring(start, end);
  }
  return "";
}

// ============================================================================
// Streaming HTML / XML / RSS Parser (Reads from any Stream — SD File or Memory)
// ============================================================================
struct StreamParserState {
  String baseUrl;
  String title;
  std::vector<WebBlock> blocks;
  bool isXmlRss = false;
  bool inTag = false;
  bool skipBlock = false;
  bool inTitle = false;
  bool inLink = false;
  bool inHeading = false;
  bool inItem = false;
  bool inItemLink = false;
  bool inItemDesc = false;
  bool lastSpace = false;

  String tagBuf;
  String textBuf;
  String currentHref;
  String pendingItemTitle;
  String pendingItemLink;
  String pendingItemDesc;

  static constexpr size_t MAX_BLOCKS = 48;

  void flushBlock(WebBlockType type, const String& href = "") {
    textBuf.trim();
    if (textBuf.length() < 2 || blocks.size() >= MAX_BLOCKS) {
      textBuf = "";
      return;
    }
    String clean = decodeEntities(textBuf);
    clean.trim();
    if (clean.length() >= 2) {
      if (clean.length() > 360) clean = clean.substring(0, 357) + "...";
      blocks.push_back({type, clean, href});
    }
    textBuf = "";
    lastSpace = false;
  }

  void processTag(const String& raw) {
    String t = raw;
    t.trim();
    if (t.length() == 0) return;

    // Unwrap <![CDATA[...]]> text directly (used by BBC Mundo & most RSS feeds!)
    if (t.startsWith("![CDATA[")) {
      String cdata = t.substring(8);
      if (cdata.endsWith("]]")) cdata = cdata.substring(0, cdata.length() - 2);
      if (textBuf.length() + cdata.length() < 420) textBuf += cdata;
      return;
    }
    // Strip comments / XML prolog
    if (t.startsWith("!--") || t.startsWith("?xml")) {
      if (t.startsWith("?xml")) isXmlRss = true;
      return;
    }

    int sp = t.indexOf(' ');
    String name = (sp > 0) ? t.substring(0, sp) : t;
    name.toLowerCase();
    if (name.endsWith("/")) name = name.substring(0, name.length() - 1);

    if (name == "rss" || name == "feed" || name == "rdf:rdf") {
      isXmlRss = true;
      return;
    }

    // RSS / Atom XML mode
    if (isXmlRss) {
      if (name == "item" || name == "entry") {
        inItem = true;
        pendingItemTitle = "";
        pendingItemLink = "";
        pendingItemDesc = "";
        textBuf = "";
      } else if (name == "/item" || name == "/entry") {
        inItem = false;
        pendingItemTitle = decodeEntities(pendingItemTitle);
        pendingItemTitle.trim();
        pendingItemDesc = decodeEntities(pendingItemDesc);
        pendingItemDesc.trim();
        pendingItemLink.trim();
        if (pendingItemTitle.length() > 0 && blocks.size() < MAX_BLOCKS) {
          if (pendingItemLink.length() > 0) {
            blocks.push_back({WebBlockType::LINK, pendingItemTitle, resolveUrl(baseUrl, pendingItemLink)});
          } else {
            blocks.push_back({WebBlockType::HEADING, pendingItemTitle, ""});
          }
          if (pendingItemDesc.length() > 3 && blocks.size() < MAX_BLOCKS) {
            if (pendingItemDesc.length() > 260) pendingItemDesc = pendingItemDesc.substring(0, 257) + "...";
            blocks.push_back({WebBlockType::PARAGRAPH, pendingItemDesc, ""});
          }
        }
        textBuf = "";
      } else if (name == "title") {
        inTitle = true; textBuf = "";
      } else if (name == "/title") {
        inTitle = false;
        if (inItem) pendingItemTitle = textBuf;
        else if (title.length() == 0) { title = decodeEntities(textBuf); title.trim(); }
        textBuf = "";
      } else if (name == "link") {
        String atomHref = extractAttr(t, "href");
        if (inItem && atomHref.length() > 0) pendingItemLink = atomHref;
        else { inItemLink = true; textBuf = ""; }
      } else if (name == "/link") {
        inItemLink = false;
        if (inItem && pendingItemLink.length() == 0) pendingItemLink = textBuf;
        textBuf = "";
      } else if (name == "description" || name == "summary") {
        inItemDesc = true; textBuf = "";
      } else if (name == "/description" || name == "/summary") {
        inItemDesc = false;
        if (inItem) pendingItemDesc = textBuf;
        textBuf = "";
      }
      return;
    }

    // Standard HTML mode
    if (name == "script" || name == "style" || name == "noscript" || name == "svg" || name == "nav" || name == "footer") {
      skipBlock = true;
      return;
    }
    if (name == "/script" || name == "/style" || name == "/noscript" || name == "/svg" || name == "/nav" || name == "/footer") {
      skipBlock = false;
      return;
    }
    if (skipBlock) return;

    if (name == "title") {
      inTitle = true; textBuf = "";
    } else if (name == "/title") {
      inTitle = false;
      if (title.length() == 0) { title = decodeEntities(textBuf); title.trim(); }
      textBuf = "";
    } else if (name == "h1" || name == "h2" || name == "h3") {
      flushBlock(WebBlockType::PARAGRAPH);
      inHeading = true;
    } else if (name == "/h1" || name == "/h2" || name == "/h3") {
      flushBlock(WebBlockType::HEADING);
      inHeading = false;
    } else if (name == "a") {
      String rawHref = extractAttr(t, "href");
      String resolved = resolveUrl(baseUrl, rawHref);
      if (resolved.length() > 0) {
        flushBlock(inHeading ? WebBlockType::HEADING : WebBlockType::PARAGRAPH);
        inLink = true;
        currentHref = resolved;
      }
    } else if (name == "/a") {
      if (inLink) {
        flushBlock(WebBlockType::LINK, currentHref);
        inLink = false;
        currentHref = "";
      }
    } else if (name == "li") {
      flushBlock(WebBlockType::PARAGRAPH);
    } else if (name == "/li") {
      flushBlock(WebBlockType::LIST_ITEM);
    } else if (name == "p" || name == "/p" || name == "div" || name == "/div" || name == "br" || name == "tr" || name == "/tr") {
      if (!inLink) flushBlock(inHeading ? WebBlockType::HEADING : WebBlockType::PARAGRAPH);
    }
  }

  void feedChar(char c) {
    if (blocks.size() >= MAX_BLOCKS) return;
    if (c == '<') {
      inTag = true;
      tagBuf = "";
      return;
    }
    if (inTag) {
      if (c == '>') {
        inTag = false;
        processTag(tagBuf);
      } else if (tagBuf.length() < 320) {
        tagBuf += c;
      }
      return;
    }
    if (skipBlock) return;

    // Collapse whitespace cleanly
    if (c == '\r' || c == '\n' || c == '\t' || c == ' ') {
      if (!lastSpace && textBuf.length() > 0) {
        textBuf += ' ';
        lastSpace = true;
      }
    } else {
      if (textBuf.length() < 420) textBuf += c;
      lastSpace = false;
    }
  }

  void finish() {
    if (!isXmlRss && textBuf.length() > 2) {
      flushBlock(inHeading ? WebBlockType::HEADING : WebBlockType::PARAGRAPH);
    }
  }
};

// Parse raw file from MicroSD in small 1 KB chunks (constant < 2 KB RAM!)
inline bool parseFromSDFile(const char* path, const String& baseUrl, String& outTitle, std::vector<WebBlock>& outBlocks, size_t& outBytes) {
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  outBytes = f.size();

  // Peek first non-space byte to detect JSON
  char first = 0;
  while (f.available()) {
    char c = f.read();
    if (c > ' ') { first = c; break; }
  }
  f.seek(0);

  if (first == '{' || first == '[') {
    outTitle = "JSON // " + baseUrl;
    String raw;
    raw.reserve(min((size_t)3000, outBytes));
    uint8_t buf[512];
    while (f.available() && raw.length() < 2800) {
      int r = f.read(buf, sizeof(buf));
      if (r <= 0) break;
      for (int i = 0; i < r && raw.length() < 2800; i++) raw += (char)buf[i];
    }
    f.close();
    outBlocks.push_back({WebBlockType::PARAGRAPH, raw, ""});
    return true;
  }

  StreamParserState parser;
  parser.baseUrl = baseUrl;
  uint8_t chunk[1024];
  size_t totalRead = 0;
  // Cap parsing scan at 160 KB so even huge pages parse in < 250 ms
  while (f.available() && totalRead < 163840 && parser.blocks.size() < StreamParserState::MAX_BLOCKS) {
    int r = f.read(chunk, sizeof(chunk));
    if (r <= 0) break;
    totalRead += r;
    for (int i = 0; i < r; i++) parser.feedChar((char)chunk[i]);
  }
  parser.finish();
  f.close();

  outTitle = parser.title.length() > 0 ? parser.title : baseUrl;
  outBlocks = std::move(parser.blocks);
  return true;
}

inline void loadBookmarks() {
  ensureMutex();
  std::vector<WebBookmark> bms;

  if (BoardHAL::g_state.sd_ok && SD.exists("/web/bookmarks.json")) {
    File f = SD.open("/web/bookmarks.json", FILE_READ);
    if (f) {
      JsonDocument doc;
      if (deserializeJson(doc, f) == DeserializationError::Ok && doc.is<JsonArray>()) {
        for (JsonObject item : doc.as<JsonArray>()) {
          if (item["name"].is<const char*>() && item["url"].is<const char*>()) {
            bms.push_back({item["name"].as<const char*>(), item["url"].as<const char*>()});
          }
        }
      }
      f.close();
    }
  }

  if (bms.empty()) {
    bms = {
      {"Noticias BBC",  "https://feeds.bbci.co.uk/mundo/rss.xml"},
      {"Wikipedia ESP", "https://es.m.wikipedia.org/wiki/ESP32"},
      {"Buscar DDG",    "https://html.duckduckgo.com/lite/?q=ESP32-S3"},
      {"Hacker News",   "https://news.ycombinator.com/rss"},
      {"Local MicroSD", "sd:///web/saved/bienvenida.html"}
    };
  }

  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    g_bookmarks = bms;
    xSemaphoreGive(g_mutex);
  }
}

inline void refreshSDFileList() {
  ensureMutex();
  std::vector<String> files;
  if (BoardHAL::g_state.sd_ok) {
    ensureSDDirs();
    File dir = SD.open("/web/saved");
    if (dir && dir.isDirectory()) {
      File entry = dir.openNextFile();
      while (entry && files.size() < 20) {
        if (!entry.isDirectory()) {
          String n = entry.name();
          if (!n.startsWith("/")) n = "/web/saved/" + n;
          files.push_back(n);
        }
        entry = dir.openNextFile();
      }
      dir.close();
    }
  }
  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
    g_sdFiles = files;
    xSemaphoreGive(g_mutex);
  }
}

inline bool saveCurrentCacheToSD() {
  if (!BoardHAL::g_state.sd_ok) return false;
  ensureSDDirs();
  if (!SD.exists("/web/cache/page.raw")) return false;

  // Build safe filename from timestamp
  char dstPath[64];
  snprintf(dstPath, sizeof(dstPath), "/web/saved/pag_%lu.html", (unsigned long)(millis() / 1000));
  File src = SD.open("/web/cache/page.raw", FILE_READ);
  File dst = SD.open(dstPath, FILE_WRITE);
  if (!src || !dst) {
    if (src) src.close();
    if (dst) dst.close();
    return false;
  }
  uint8_t buf[1024];
  while (src.available()) {
    int r = src.read(buf, sizeof(buf));
    if (r > 0) dst.write(buf, r);
  }
  src.close();
  dst.close();
  refreshSDFileList();
  return true;
}

inline void fetchTask(void* param) {
  String* urlPtr = (String*)param;
  String input = *urlPtr;
  delete urlPtr;
  input.trim();

  // Smart search bar: if user types plain words (no dots & no scheme), search DuckDuckGo Lite!
  String url = input;
  if (!url.startsWith("http://") && !url.startsWith("https://") && !url.startsWith("sd://")) {
    if (url.indexOf('.') < 0 || url.indexOf(' ') >= 0) {
      url = "https://html.duckduckgo.com/lite/?q=" + urlEncode(input);
    } else {
      url = "https://" + url;
    }
  }

  String title = url;
  String stats = "";
  std::vector<WebBlock> blocks;
  uint32_t tStart = millis();

  if (url.startsWith("sd://")) {
    String sdPath = url.substring(5);
    if (!BoardHAL::g_state.sd_ok) {
      title = "MicroSD no detectada";
      blocks.push_back({WebBlockType::PARAGRAPH, "Inserta una tarjeta MicroSD en FAT32 con archivos en /web/saved/ para usar el motor offline.", ""});
    } else if (!SD.exists(sdPath)) {
      title = "Archivo SD no encontrado";
      blocks.push_back({WebBlockType::PARAGRAPH, "No existe: " + sdPath + "\nUsa 'GUARDAR SD' en cualquier página web para guardarla localmente.", ""});
    } else {
      size_t sz = 0;
      parseFromSDFile(sdPath.c_str(), url, title, blocks, sz);
      stats = "LOCAL SD · " + String((unsigned)(sz / 1024)) + " KB · " + String(blocks.size()) + " bloques · " + String(millis() - tStart) + " ms";
    }
  } else if (WiFi.status() != WL_CONNECTED) {
    title = "Sin conexión Wi-Fi";
    blocks.push_back({WebBlockType::PARAGRAPH, "Conéctate a una red Wi-Fi en Ajustes -> Wi-Fi para navegar en vivo, o abre archivos locales desde 'ARCHIVOS SD'.", ""});
    stats = "OFFLINE";
  } else {
    HTTPClient http;
    http.setTimeout(9000);
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    http.setUserAgent("Mozilla/5.0 (compatible; NothingMetroOS/1.5; ESP32-S3)");

    WiFiClientSecure secClient;
    bool ok = false;
    if (url.startsWith("https://")) {
      secClient.setInsecure();
      ok = http.begin(secClient, url);
    } else {
      ok = http.begin(url);
    }

    if (ok) {
      int code = http.GET();
      if (code >= 200 && code < 400) {
        WiFiClient* stream = http.getStreamPtr();
        int expectedLen = http.getSize();
        size_t totalBytes = 0;

        if (BoardHAL::g_state.sd_ok) {
          // STREAM DIRECTLY TO MICROSD CACHE (handles large HTML/XML/RSS without saturating RAM!)
          ensureSDDirs();
          File cacheF = SD.open("/web/cache/page.raw", FILE_WRITE);
          if (cacheF) {
            uint8_t buf[1024];
            uint32_t t0 = millis();
            uint32_t lastRx = t0;
            while (totalBytes < 200000 && (millis() - t0) < 7500) {
              if (expectedLen > 0 && (int)totalBytes >= expectedLen) break;
              size_t avail = stream->available();
              if (avail > 0) {
                int r = stream->readBytes(buf, min(avail, sizeof(buf)));
                if (r > 0) { cacheF.write(buf, r); totalBytes += r; lastRx = millis(); }
              } else {
                if (!http.connected() || (totalBytes > 0 && (millis() - lastRx) > 900)) break;
                delay(5);
              }
            }
            cacheF.close();
            http.end();

            size_t parsedSz = 0;
            parseFromSDFile("/web/cache/page.raw", url, title, blocks, parsedSz);
            stats = "SD STREAM · " + String((unsigned)(totalBytes / 1024)) + " KB · " + String(blocks.size()) + " bloques · " + String(millis() - tStart) + " ms";
          } else {
            http.end();
            title = "Error de escritura en SD";
          }
        } else {
          // PSRAM streaming fallback when no MicroSD is inserted
          StreamParserState parser;
          parser.baseUrl = url;
          uint8_t buf[1024];
          uint32_t t0 = millis();
          while (http.connected() && totalBytes < 90000 && (millis() - t0) < 6500 && parser.blocks.size() < StreamParserState::MAX_BLOCKS) {
            size_t avail = stream->available();
            if (avail > 0) {
              int r = stream->readBytes(buf, min(avail, sizeof(buf)));
              if (r > 0) {
                totalBytes += r;
                for (int i = 0; i < r; i++) parser.feedChar((char)buf[i]);
              }
            } else {
              delay(5);
            }
          }
          parser.finish();
          http.end();
          title = parser.title.length() > 0 ? parser.title : url;
          blocks = std::move(parser.blocks);
          stats = "RAM STREAM · " + String((unsigned)(totalBytes / 1024)) + " KB · " + String(blocks.size()) + " bloques · " + String(millis() - tStart) + " ms";
        }

        if (blocks.empty()) {
          blocks.push_back({WebBlockType::PARAGRAPH, "(Página descargada sin texto estructurado o requiere JavaScript en cliente. Prueba RSS, Wikipedia, DuckDuckGo Lite o un archivo HTML en MicroSD).", ""});
        }
      } else {
        http.end();
        title = "Error HTTP " + String(code);
        blocks.push_back({WebBlockType::PARAGRAPH, "No se pudo cargar " + url + " (código " + String(code) + ").", ""});
        stats = "HTTP " + String(code);
      }
    } else {
      title = "URL inválida";
      blocks.push_back({WebBlockType::PARAGRAPH, "No se pudo abrir conexión hacia: " + url, ""});
      stats = "ERROR";
    }
  }

  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(150)) == pdTRUE) {
    if (g_currentUrl.length() > 0 && g_currentUrl != url) {
      g_history.push_back(g_currentUrl);
      if (g_history.size() > 16) g_history.erase(g_history.begin());
    }
    g_currentUrl = url;
    g_pageTitle  = title;
    g_pageStats  = stats;
    g_blocks     = std::move(blocks);
    g_dirty      = true;
    xSemaphoreGive(g_mutex);
  }
  g_loading = false;
  vTaskDelete(nullptr);
}

inline void openUrl(const String& url) {
  ensureMutex();
  if (g_loading) return;
  g_loading = true;
  NetServices::stopBleScan(); // Keep internal SRAM free for HTTPS TLS handshakes
  String* arg = new String(url);
  // Keep stack in internal SRAM (6 KB) to avoid PSRAM bus contention with RGB LCD DMA
  if (xTaskCreatePinnedToCore(fetchTask, "metronet", 6144, arg, 1, nullptr, 0) != pdPASS) {
    xTaskCreatePinnedToCoreWithCaps(fetchTask, "metronet", 12288, arg, 1, nullptr, 0,
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
}

inline bool canGoBack() {
  return !g_history.empty();
}

inline void goBack() {
  ensureMutex();
  if (g_loading) return;
  String prev = "";
  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    if (!g_history.empty()) {
      prev = g_history.back();
      g_history.pop_back();
    }
    xSemaphoreGive(g_mutex);
  }
  if (prev.length() > 0) {
    g_currentUrl = ""; // Prevent re-pushing popped page
    openUrl(prev);
  }
}

} // namespace WebEngine
