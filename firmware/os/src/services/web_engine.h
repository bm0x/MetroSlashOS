#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <SD.h>
#include <ArduinoJson.h>
#include "esp_heap_caps.h"
#include <Waveshare7HAL.h>
#include "freertos/idf_additions.h"
#include "../core/os_config.h"
#include "net_services.h"
#include "micro_js.h"
#include <vector>
#include <map>

// ============================================================================
// MetroNet Engine v2.0 HÍBRIDO — HTML + CSS + Micro-JS + MODO PRO (Chromium)
// ============================================================================
// 1. AUTÓNOMO (ESP32-S3): Parser HTML/XML/RSS + CSS (colores, fondos, bordes,
//    alineación, tamaños) + elementos interactivos (<input>, <button onclick>)
//    + motor embebido Micro-JS con DOM en vivo (getElementById, style, alert).
// 2. MODO PRO (PC Chromium): Descarga cuadros 800x388 RGB565 nítidos directos
//    a Octal PSRAM (620 KB) desde scripts/metronet_pro.mjs y envía toques,
//    scroll y teclado táctil para navegar cualquier web moderna HTML5/CSS3/JS!
// ============================================================================

enum class WebBlockType : uint8_t {
  HEADING = 0,
  PARAGRAPH,
  LIST_ITEM,
  LINK,
  BUTTON,
  TEXT_INPUT,
  CODE,
  DIVIDER,
  META
};

struct WebCssStyle {
  bool     hasColor  = false;
  uint32_t color     = 0xFFFFFF;
  bool     hasBg     = false;
  uint32_t bg        = 0x000000;
  bool     hasBorder = false;
  uint32_t border    = 0x262626;
  uint8_t  align     = 0; // 0=left, 1=center, 2=right
  uint8_t  fontSize  = 0; // 0=default, 1=sm12, 2=sg16, 3=sg20, 4=doto28
};

struct WebBlock {
  WebBlockType type = WebBlockType::PARAGRAPH;
  String text;
  String href;       // Link URL or input placeholder
  String id;         // HTML id="..." for Micro-JS DOM
  String onClick;    // onclick="..." JS handler
  String value;      // Live value for <input>
  uint8_t level = 2; // Heading level 1..3
  WebCssStyle css;
};

struct WebBookmark {
  String name;
  String url;
};

namespace WebEngine {

inline SemaphoreHandle_t g_mutex = nullptr;
inline volatile bool g_loading = false;
inline volatile bool g_dirty = false;

inline String g_currentUrl = "app://demo";
inline String g_pageTitle  = "MetroNet v2.0 Híbrido";
inline String g_pageStats  = "HTML + CSS + Micro-JS · Modo Pro listo";
inline std::vector<WebBlock>    g_blocks;
inline std::vector<String>      g_history;
inline std::vector<WebBookmark> g_bookmarks;
inline std::vector<String>      g_sdFiles;
inline String                   g_pageScript;
inline MicroJS::Engine          g_js;
inline String                   g_pendingToast;
inline String                   g_pendingNavUrl;

// ---- MODO PRO (Chromium Remote 800x388 RGB565 Viewport in Octal PSRAM) ----
static constexpr int PRO_W = 800;
static constexpr int PRO_H = 388;
static constexpr size_t PRO_BYTES = (size_t)PRO_W * PRO_H * 2;
inline bool          g_proMode = false;
inline uint16_t*     g_proFb = nullptr;
inline volatile bool g_proHasFrame = false;
inline volatile bool g_proBusy = false;
inline volatile bool g_proFrameDirty = false;
inline String        g_proStatus = "MODO PRO listo · Inicia scripts/metronet_pro.mjs en tu PC";

inline void ensureMutex() {
  if (!g_mutex) g_mutex = xSemaphoreCreateMutex();
}

inline bool ensureProBuffer() {
  if (!g_proFb) {
    g_proFb = (uint16_t*)heap_caps_malloc(PRO_BYTES, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (g_proFb) memset(g_proFb, 0, PRO_BYTES);
  }
  return g_proFb != nullptr;
}

inline void ensureSDDirs() {
  if (!BoardHAL::g_state.sd_ok) return;
  BoardHAL::SdLockGuard sdGuard;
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
  if (href.startsWith("http://") || href.startsWith("https://") || href.startsWith("sd://") || href.startsWith("app://")) return href;
  if (href.startsWith("//")) return "https:" + href;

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
      } else if (enc[i] == '+') dec += ' ';
      else dec += enc[i];
    }
    if (dec.startsWith("http://") || dec.startsWith("https://")) return dec;
  }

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
  while (pos > 0 && isalnum((unsigned char)lower[pos - 1])) {
    pos = lower.indexOf(key, pos + 1);
  }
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
// CSS COLOR & DECLARATION PARSER (#RRGGBB, #RGB, rgb(), named colors)
// ============================================================================
inline bool parseCssColor(String v, uint32_t& outHex) {
  v.trim();
  v.toLowerCase();
  if (v.length() == 0 || v == "none" || v == "transparent" || v == "inherit") return false;
  if (v[0] == '#') {
    String h = v.substring(1);
    if (h.length() == 3) {
      char exp[7] = {h[0], h[0], h[1], h[1], h[2], h[2], 0};
      outHex = (uint32_t)strtoul(exp, nullptr, 16);
      return true;
    } else if (h.length() == 6) {
      outHex = (uint32_t)strtoul(h.c_str(), nullptr, 16);
      return true;
    }
    return false;
  }
  if (v.startsWith("rgb(")) {
    int r = 0, g = 0, b = 0;
    if (sscanf(v.c_str() + 4, "%d , %d , %d", &r, &g, &b) == 3) {
      outHex = ((uint32_t)constrain(r, 0, 255) << 16) |
               ((uint32_t)constrain(g, 0, 255) << 8)  |
                (uint32_t)constrain(b, 0, 255);
      return true;
    }
  }
  static const struct { const char* name; uint32_t hex; } NAMED[] = {
    {"white", 0xFFFFFF}, {"black", 0x000000}, {"red", 0xD71921}, {"crimson", 0xDC143C},
    {"green", 0x2ED573}, {"lime", 0x32FF7E}, {"blue", 0x1E90FF}, {"cyan", 0x00D2D3},
    {"aqua", 0x00FFFF}, {"yellow", 0xFFD32A}, {"gold", 0xFFA502}, {"orange", 0xFF7F50},
    {"purple", 0x9B59B6}, {"magenta", 0xFF00FF}, {"pink", 0xFF6B81}, {"gray", 0x888888},
    {"grey", 0x888888}, {"silver", 0xCCCCCC}, {"navy", 0x1B1464}, {"teal", 0x009432}
  };
  for (const auto& c : NAMED) {
    if (v == c.name) { outHex = c.hex; return true; }
  }
  return false;
}

inline void applyCssDeclarations(const String& decls, WebCssStyle& st) {
  int start = 0;
  while (start < (int)decls.length()) {
    int semi = decls.indexOf(';', start);
    if (semi < 0) semi = decls.length();
    String pair = decls.substring(start, semi);
    start = semi + 1;
    int col = pair.indexOf(':');
    if (col <= 0) continue;
    String k = pair.substring(0, col); k.trim(); k.toLowerCase();
    String v = pair.substring(col + 1); v.trim();
    uint32_t hex = 0;
    if (k == "color") {
      if (parseCssColor(v, hex)) { st.hasColor = true; st.color = hex; }
    } else if (k == "background" || k == "background-color") {
      if (parseCssColor(v, hex)) { st.hasBg = true; st.bg = hex; }
    } else if (k == "border-color" || k == "border") {
      int sp = v.lastIndexOf(' ');
      String tok = (sp >= 0) ? v.substring(sp + 1) : v;
      if (parseCssColor(tok, hex)) { st.hasBorder = true; st.border = hex; }
    } else if (k == "text-align") {
      v.toLowerCase();
      if (v == "center") st.align = 1;
      else if (v == "right") st.align = 2;
      else st.align = 0;
    } else if (k == "font-size") {
      int px = v.toInt();
      if (px >= 24) st.fontSize = 4;
      else if (px >= 18) st.fontSize = 3;
      else if (px >= 14) st.fontSize = 2;
      else if (px > 0)   st.fontSize = 1;
    }
  }
}

// ============================================================================
// Streaming HTML / CSS / XML / RSS + Inline <script> Parser
// ============================================================================
struct StreamParserState {
  String baseUrl;
  String title;
  String scripts;
  std::vector<WebBlock> blocks;
  std::map<String, WebCssStyle> cssRules;

  bool isXmlRss   = false;
  bool inTag      = false;
  bool skipBlock  = false;
  bool inStyle    = false;
  bool inScript   = false;
  bool inTitle    = false;
  bool inLink     = false;
  bool inButton   = false;
  bool inCode     = false;
  uint8_t headingLvl = 0;
  bool inItem     = false;
  bool inItemLink = false;
  bool inItemDesc = false;
  bool lastSpace  = false;

  String tagBuf;
  String textBuf;
  String styleBuf;
  String scriptBuf;
  String currentHref;
  String currentId;
  String currentOnClick;
  WebCssStyle currentCss;

  String pendingItemTitle;
  String pendingItemLink;
  String pendingItemDesc;

  static constexpr size_t MAX_BLOCKS = 56;

  void parseCssStylesheet(const String& cssText) {
    int pos = 0;
    while (pos < (int)cssText.length()) {
      int lb = cssText.indexOf('{', pos);
      if (lb < 0) break;
      int rb = cssText.indexOf('}', lb + 1);
      if (rb < 0) break;
      String sel = cssText.substring(pos, lb);
      String decl = cssText.substring(lb + 1, rb);
      pos = rb + 1;
      // Split comma-separated selectors
      int s0 = 0;
      while (s0 < (int)sel.length()) {
        int cm = sel.indexOf(',', s0);
        if (cm < 0) cm = sel.length();
        String one = sel.substring(s0, cm);
        one.trim();
        one.toLowerCase();
        s0 = cm + 1;
        if (one.length() > 0 && cssRules.size() < 40) {
          applyCssDeclarations(decl, cssRules[one]);
        }
      }
    }
  }

  WebCssStyle computeStyle(const String& tagName, const String& idAttr, const String& classAttr, const String& inlineStyle) {
    WebCssStyle st;
    auto merge = [&](const WebCssStyle& src) {
      if (src.hasColor)  { st.hasColor = true;  st.color = src.color; }
      if (src.hasBg)     { st.hasBg = true;     st.bg = src.bg; }
      if (src.hasBorder) { st.hasBorder = true; st.border = src.border; }
      if (src.align)     st.align = src.align;
      if (src.fontSize)  st.fontSize = src.fontSize;
    };
    if (cssRules.count(tagName)) merge(cssRules[tagName]);
    if (classAttr.length() > 0) {
      int p = 0;
      while (p < (int)classAttr.length()) {
        int sp = classAttr.indexOf(' ', p);
        if (sp < 0) sp = classAttr.length();
        String cls = "." + classAttr.substring(p, sp);
        cls.toLowerCase();
        p = sp + 1;
        if (cssRules.count(cls)) merge(cssRules[cls]);
      }
    }
    if (idAttr.length() > 0) {
      String idSel = "#" + idAttr; idSel.toLowerCase();
      if (cssRules.count(idSel)) merge(cssRules[idSel]);
    }
    if (inlineStyle.length() > 0) applyCssDeclarations(inlineStyle, st);
    return st;
  }

  void flushBlock(WebBlockType type, const String& href = "") {
    textBuf.trim();
    if ((textBuf.length() < 1 && currentId.length() == 0) || blocks.size() >= MAX_BLOCKS) {
      textBuf = "";
      currentId = "";
      currentOnClick = "";
      currentCss = WebCssStyle{};
      return;
    }
    String clean = decodeEntities(textBuf);
    clean.trim();
    if (clean.length() >= 1 || currentId.length() > 0) {
      if (clean.length() > 360) clean = clean.substring(0, 357) + "...";
      WebBlock b;
      b.type = type;
      b.text = clean;
      b.href = href;
      b.id = currentId;
      b.onClick = currentOnClick;
      b.level = headingLvl ? headingLvl : 2;
      b.css = currentCss;
      blocks.push_back(b);
    }
    textBuf = "";
    currentId = "";
    currentOnClick = "";
    currentCss = WebCssStyle{};
    lastSpace = false;
  }

  void processTag(const String& raw) {
    String t = raw;
    t.trim();
    if (t.length() == 0) return;

    // Unwrap <![CDATA[...]]> directly
    if (t.startsWith("![CDATA[")) {
      String cdata = t.substring(8);
      if (cdata.endsWith("]]")) cdata = cdata.substring(0, cdata.length() - 2);
      if (textBuf.length() + cdata.length() < 420) textBuf += cdata;
      return;
    }
    if (t.startsWith("!--") || t.startsWith("?xml") || t.startsWith("!DOCTYPE") || t.startsWith("!doctype")) {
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
        inItem = true; pendingItemTitle = ""; pendingItemLink = ""; pendingItemDesc = ""; textBuf = "";
      } else if (name == "/item" || name == "/entry") {
        inItem = false;
        pendingItemTitle = decodeEntities(pendingItemTitle); pendingItemTitle.trim();
        pendingItemDesc  = decodeEntities(pendingItemDesc);  pendingItemDesc.trim();
        pendingItemLink.trim();
        if (pendingItemTitle.length() > 0 && blocks.size() < MAX_BLOCKS) {
          WebBlock b;
          b.type = pendingItemLink.length() ? WebBlockType::LINK : WebBlockType::HEADING;
          b.text = pendingItemTitle;
          b.href = pendingItemLink.length() ? resolveUrl(baseUrl, pendingItemLink) : "";
          blocks.push_back(b);
          if (pendingItemDesc.length() > 3 && blocks.size() < MAX_BLOCKS) {
            if (pendingItemDesc.length() > 260) pendingItemDesc = pendingItemDesc.substring(0, 257) + "...";
            WebBlock d; d.type = WebBlockType::PARAGRAPH; d.text = pendingItemDesc;
            blocks.push_back(d);
          }
        }
        textBuf = "";
      } else if (name == "title") { inTitle = true; textBuf = ""; }
      else if (name == "/title") {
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
      } else if (name == "description" || name == "summary") { inItemDesc = true; textBuf = ""; }
      else if (name == "/description" || name == "/summary") {
        inItemDesc = false;
        if (inItem) pendingItemDesc = textBuf;
        textBuf = "";
      }
      return;
    }

    // Handle <style> & <script> capture
    if (name == "style") { inStyle = true; styleBuf = ""; return; }
    if (name == "/style") { inStyle = false; parseCssStylesheet(styleBuf); styleBuf = ""; return; }
    if (name == "script") {
      // Only capture inline scripts (ignore external src="..." heavy bundles)
      if (extractAttr(t, "src").length() == 0) { inScript = true; scriptBuf = ""; }
      else skipBlock = true;
      return;
    }
    if (name == "/script") {
      if (inScript && scripts.length() + scriptBuf.length() < 8192) {
        scripts += scriptBuf + "\n";
      }
      inScript = false; skipBlock = false; scriptBuf = "";
      return;
    }
    if (name == "noscript" || name == "svg" || name == "nav" || name == "footer") { skipBlock = true; return; }
    if (name == "/noscript" || name == "/svg" || name == "/nav" || name == "/footer") { skipBlock = false; return; }
    if (skipBlock || inStyle || inScript) return;

    String idAttr    = extractAttr(t, "id");
    String classAttr = extractAttr(t, "class");
    String stAttr    = extractAttr(t, "style");
    String clickAttr = extractAttr(t, "onclick");

    if (name == "title") { inTitle = true; textBuf = ""; }
    else if (name == "/title") {
      inTitle = false;
      if (title.length() == 0) { title = decodeEntities(textBuf); title.trim(); }
      textBuf = "";
    } else if (name == "hr") {
      flushBlock(WebBlockType::PARAGRAPH);
      if (blocks.size() < MAX_BLOCKS) {
        WebBlock d; d.type = WebBlockType::DIVIDER;
        d.css = computeStyle("hr", idAttr, classAttr, stAttr);
        blocks.push_back(d);
      }
    } else if (name == "input") {
      flushBlock(WebBlockType::PARAGRAPH);
      if (blocks.size() < MAX_BLOCKS) {
        String itype = extractAttr(t, "type"); itype.toLowerCase();
        WebBlock b;
        b.id = idAttr;
        b.onClick = clickAttr;
        b.css = computeStyle("input", idAttr, classAttr, stAttr);
        if (itype == "button" || itype == "submit") {
          b.type = WebBlockType::BUTTON;
          b.text = extractAttr(t, "value");
          if (b.text.length() == 0) b.text = "ENVIAR";
        } else {
          b.type = WebBlockType::TEXT_INPUT;
          b.value = extractAttr(t, "value");
          b.href = extractAttr(t, "placeholder");
          b.text = b.value;
        }
        blocks.push_back(b);
      }
    } else if (name == "button") {
      flushBlock(WebBlockType::PARAGRAPH);
      inButton = true;
      currentId = idAttr;
      currentOnClick = clickAttr;
      currentCss = computeStyle("button", idAttr, classAttr, stAttr);
    } else if (name == "/button") {
      if (inButton) {
        flushBlock(WebBlockType::BUTTON);
        inButton = false;
      }
    } else if (name == "pre" || name == "code") {
      if (name == "pre") flushBlock(WebBlockType::PARAGRAPH);
      inCode = true;
      if (idAttr.length()) currentId = idAttr;
      currentCss = computeStyle(name, idAttr, classAttr, stAttr);
    } else if (name == "/pre" || name == "/code") {
      if (inCode) { flushBlock(WebBlockType::CODE); inCode = false; }
    } else if (name == "h1" || name == "h2" || name == "h3") {
      flushBlock(WebBlockType::PARAGRAPH);
      headingLvl = (uint8_t)(name[1] - '0');
      currentId = idAttr;
      currentCss = computeStyle(name, idAttr, classAttr, stAttr);
    } else if (name == "/h1" || name == "/h2" || name == "/h3") {
      flushBlock(WebBlockType::HEADING);
      headingLvl = 0;
    } else if (name == "a") {
      String rawHref = extractAttr(t, "href");
      String resolved = resolveUrl(baseUrl, rawHref);
      if (resolved.length() > 0 || clickAttr.length() > 0) {
        flushBlock(headingLvl ? WebBlockType::HEADING : WebBlockType::PARAGRAPH);
        inLink = true;
        currentHref = resolved;
        currentId = idAttr;
        currentOnClick = clickAttr;
        currentCss = computeStyle("a", idAttr, classAttr, stAttr);
      }
    } else if (name == "/a") {
      if (inLink) {
        flushBlock(currentHref.length() ? WebBlockType::LINK : WebBlockType::BUTTON, currentHref);
        inLink = false; currentHref = "";
      }
    } else if (name == "li") {
      flushBlock(WebBlockType::PARAGRAPH);
      currentId = idAttr;
      currentCss = computeStyle("li", idAttr, classAttr, stAttr);
    } else if (name == "/li") {
      flushBlock(WebBlockType::LIST_ITEM);
    } else if (name == "p" || name == "div" || name == "blockquote" || name == "span") {
      if (name != "span" && !inLink && !inButton) flushBlock(headingLvl ? WebBlockType::HEADING : WebBlockType::PARAGRAPH);
      if (idAttr.length() || classAttr.length() || stAttr.length()) {
        if (idAttr.length()) currentId = idAttr;
        if (clickAttr.length()) currentOnClick = clickAttr;
        currentCss = computeStyle(name, idAttr, classAttr, stAttr);
      }
    } else if (name == "/p" || name == "/div" || name == "/blockquote" || name == "br" || name == "tr" || name == "/tr") {
      if (!inLink && !inButton) flushBlock(headingLvl ? WebBlockType::HEADING : WebBlockType::PARAGRAPH);
    }
  }

  void feedChar(char c) {
    if (blocks.size() >= MAX_BLOCKS && !inScript && !inStyle) return;
    if (c == '<') {
      inTag = true;
      tagBuf = "";
      return;
    }
    if (inTag) {
      if (c == '>') {
        inTag = false;
        processTag(tagBuf);
      } else if (tagBuf.length() < 360) {
        tagBuf += c;
      }
      return;
    }
    if (inStyle) {
      if (styleBuf.length() < 4096) styleBuf += c;
      return;
    }
    if (inScript) {
      if (scriptBuf.length() < 6144) scriptBuf += c;
      return;
    }
    if (skipBlock) return;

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
    if (!isXmlRss && (textBuf.length() > 0 || currentId.length() > 0)) {
      flushBlock(headingLvl ? WebBlockType::HEADING : WebBlockType::PARAGRAPH);
    }
  }
};

// Built-in interactive HTML + CSS + Micro-JS showcase (zero SD required!)
inline const char* getBuiltInDemoHtml() {
  return R"HTML(<!DOCTYPE html>
<html>
<head>
<title>MetroNet v2.0 — Demo HTML + CSS + Micro-JS</title>
<style>
  h1 { color: #D71921; font-size: 26px; }
  .card { background-color: #161616; border-color: #333333; color: #FFFFFF; }
  .accent { background-color: #D71921; color: #FFFFFF; }
  .ok { background-color: #0F291A; border-color: #2ED573; color: #2ED573; }
  #counter { color: #FFD32A; font-size: 22px; background-color: #141414; border-color: #FFD32A; }
</style>
</head>
<body>
  <h1>METRONET v2.0 HÍBRIDO</h1>
  <p class="card">Motor nativo HTML + CSS + Micro-JS corriendo en Octal PSRAM (sin internet) + Modo PRO remoto con Chromium real desde tu PC.</p>
  <hr>
  <p id="counter">Contador JS: 0</p>
  <button class="accent" onclick="sumar()">+1 CONTADOR (JAVASCRIPT)</button>
  <button onclick="mostrarSys()">LEER SRAM / PSRAM / HORA (JS)</button>
  <input id="nombre" type="text" placeholder="Escribe tu nombre aquí..." value="Rafael">
  <button onclick="saludar()">SALUDAR CON MICRO-JS</button>
  <p id="salida" class="ok">Listo · Toca cualquier botón para ejecutar JavaScript en vivo.</p>
  <script>
    let n = 0;
    function sumar() {
      n++;
      document.getElementById("counter").innerText = "Contador JS: " + n;
      if (n >= 5) {
        document.getElementById("counter").style.color = "#2ED573";
        document.getElementById("salida").innerText = "¡Llegaste a " + n + " clics con Micro-JS nativo!";
      }
    }
    function saludar() {
      let nom = document.getElementById("nombre").value;
      document.getElementById("salida").innerText = "Hola " + nom + " · MetroSlashOS v2.2.0 (" + sys.time() + ")";
      alert("Hola " + nom + " desde Micro-JS!");
    }
    function mostrarSys() {
      document.getElementById("salida").innerText = "SRAM " + sys.sram() + " KB · PSRAM " + sys.psram() + " KB · IP " + sys.ip();
    }
  </script>
</body>
</html>)HTML";
}

// Wire MicroJS DOM callbacks directly to g_blocks (called under main UI thread)
inline void initJsDomBridge() {
  MicroJS::DomBridge dom;
  dom.getText = [](const String& id) -> String {
    for (const auto& b : g_blocks) if (b.id == id) return b.text;
    return "";
  };
  dom.setText = [](const String& id, const String& val) {
    for (auto& b : g_blocks) {
      if (b.id == id) { b.text = val; g_dirty = true; return; }
    }
  };
  dom.getValue = [](const String& id) -> String {
    for (const auto& b : g_blocks) if (b.id == id) return b.value.length() ? b.value : b.text;
    return "";
  };
  dom.setValue = [](const String& id, const String& val) {
    for (auto& b : g_blocks) {
      if (b.id == id) { b.value = val; b.text = val; g_dirty = true; return; }
    }
  };
  dom.setStyle = [](const String& id, const String& prop, const String& val) {
    uint32_t hex = 0;
    if (!parseCssColor(val, hex)) return;
    for (auto& b : g_blocks) {
      if (b.id == id) {
        if (prop == "color") { b.css.hasColor = true; b.css.color = hex; g_dirty = true; }
        else if (prop == "backgroundColor" || prop == "background") { b.css.hasBg = true; b.css.bg = hex; g_dirty = true; }
        else if (prop == "borderColor") { b.css.hasBorder = true; b.css.border = hex; g_dirty = true; }
        return;
      }
    }
  };
  dom.alertFn = [](const String& msg) { g_pendingToast = msg; };
  dom.navFn   = [](const String& url) { g_pendingNavUrl = url; };
  g_js.setDom(dom);
}

inline void runPageScripts() {
  initJsDomBridge();
  g_js.reset();
  if (g_pageScript.length() > 0) g_js.run(g_pageScript);
}

inline void runJsEvent(const String& code) {
  if (code.length() == 0) return;
  initJsDomBridge();
  g_js.run(code);
}

inline void setInputValueById(const String& id, const String& val) {
  ensureMutex();
  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    for (auto& b : g_blocks) {
      if (b.id == id) { b.value = val; b.text = val; break; }
    }
    xSemaphoreGive(g_mutex);
  }
}

inline bool parseFromString(const char* raw, size_t len, const String& baseUrl,
                            String& outTitle, std::vector<WebBlock>& outBlocks, String& outScript) {
  StreamParserState parser;
  parser.baseUrl = baseUrl;
  for (size_t i = 0; i < len && parser.blocks.size() < StreamParserState::MAX_BLOCKS; i++) {
    parser.feedChar(raw[i]);
  }
  parser.finish();
  outTitle = parser.title.length() > 0 ? parser.title : baseUrl;
  outBlocks = std::move(parser.blocks);
  outScript = parser.scripts;
  return true;
}

inline bool parseFromSDFile(const char* path, const String& baseUrl, String& outTitle,
                            std::vector<WebBlock>& outBlocks, String& outScript, size_t& outBytes) {
  BoardHAL::SdLockGuard sdGuard; // serialize vs Core 0 hot-plug task
  File f = SD.open(path, FILE_READ);
  if (!f) return false;
  outBytes = f.size();

  char first = 0;
  while (f.available()) {
    char c = f.read();
    if (c > ' ') { first = c; break; }
  }
  f.seek(0);

  if (first == '{' || first == '[') {
    outTitle = "JSON // " + baseUrl;
    String raw; raw.reserve(min((size_t)3000, outBytes));
    uint8_t buf[512];
    while (f.available() && raw.length() < 2800) {
      int r = f.read(buf, sizeof(buf));
      if (r <= 0) break;
      for (int i = 0; i < r && raw.length() < 2800; i++) raw += (char)buf[i];
    }
    f.close();
    WebBlock b; b.type = WebBlockType::CODE; b.text = raw;
    outBlocks.push_back(b);
    outScript = "";
    return true;
  }

  StreamParserState parser;
  parser.baseUrl = baseUrl;
  uint8_t chunk[1024];
  size_t totalRead = 0;
  while (f.available() && totalRead < 163840) {
    int r = f.read(chunk, sizeof(chunk));
    if (r <= 0) break;
    totalRead += r;
    for (int i = 0; i < r; i++) parser.feedChar((char)chunk[i]);
  }
  parser.finish();
  f.close();

  outTitle = parser.title.length() > 0 ? parser.title : baseUrl;
  outBlocks = std::move(parser.blocks);
  outScript = parser.scripts;
  return true;
}

inline void loadBookmarks() {
  ensureMutex();
  std::vector<WebBookmark> bms;
  if (BoardHAL::g_state.sd_ok) {
    BoardHAL::SdLockGuard sdGuard;
    if (SD.exists("/web/bookmarks.json")) {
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
  }
  if (bms.empty()) {
    bms = {
      {"Demo HTML+JS",  "app://demo"},
      {"Noticias BBC",  "https://feeds.bbci.co.uk/mundo/rss.xml"},
      {"Wikipedia ESP", "https://es.m.wikipedia.org/wiki/ESP32"},
      {"Buscar DDG",    "https://html.duckduckgo.com/lite/?q=ESP32-S3"},
      {"Hacker News",   "https://news.ycombinator.com/rss"}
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
    BoardHAL::SdLockGuard sdGuard;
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
  BoardHAL::SdLockGuard sdGuard;
  ensureSDDirs();
  if (!SD.exists("/web/cache/page.raw")) return false;
  char dstPath[64];
  snprintf(dstPath, sizeof(dstPath), "/web/saved/pag_%lu.html", (unsigned long)(millis() / 1000));
  File src = SD.open("/web/cache/page.raw", FILE_READ);
  File dst = SD.open(dstPath, FILE_WRITE);
  if (!src || !dst) { if (src) src.close(); if (dst) dst.close(); return false; }
  uint8_t buf[1024];
  while (src.available()) {
    int r = src.read(buf, sizeof(buf));
    if (r > 0) dst.write(buf, r);
  }
  src.close(); dst.close();
  refreshSDFileList();
  return true;
}

// ============================================================================
// MODO PRO (PC CHROMIUM REMOTE STREAMING TASK — ZERO INTERNAL SRAM!)
// ============================================================================
inline void proTask(void* param) {
  String* reqPtr = (String*)param;
  String endpoint = *reqPtr;
  delete reqPtr;

  if (WiFi.status() != WL_CONNECTED) {
    g_proStatus = "MODO PRO: Conecta Wi-Fi primero";
    g_proFrameDirty = true;
    g_proBusy = false;
    vTaskDelete(nullptr);
    return;
  }
  if (!ensureProBuffer()) {
    g_proStatus = "MODO PRO: Sin PSRAM para framebuffer 800x388";
    g_proFrameDirty = true;
    g_proBusy = false;
    vTaskDelete(nullptr);
    return;
  }

  uint32_t t0 = millis();
  HTTPClient http;
  http.setTimeout(12000);
  if (http.begin(endpoint)) {
    int code = http.GET();
    if (code == 200) {
      WiFiClient* st = http.getStreamPtr();
      uint8_t* dst = (uint8_t*)g_proFb;
      size_t got = 0;
      uint32_t lastRx = millis();
      while (got < PRO_BYTES && (millis() - t0) < 10000) {
        size_t av = st->available();
        if (av > 0) {
          size_t want = min(av, min((size_t)4096, PRO_BYTES - got));
          int r = st->readBytes(dst + got, want);
          if (r > 0) { got += r; lastRx = millis(); }
        } else {
          if (!http.connected() || (got > 0 && (millis() - lastRx) > 1500)) break;
          delay(2);
        }
      }
      http.end();
      if (got >= PRO_BYTES / 2) {
        g_proHasFrame = true;
        g_proStatus = "MODO PRO (CHROMIUM) · 800x388 RGB565 · " + String(millis() - t0) + " ms";
      } else {
        g_proStatus = "MODO PRO: Frame incompleto (" + String((unsigned)got) + " B)";
      }
    } else {
      http.end();
      g_proStatus = "MODO PRO: PC no responde (" + String(code) + ") · Ejecuta start_metronet_pro.ps1";
    }
  } else {
    g_proStatus = "MODO PRO: URL inválida (" + g_cfg.proProxyUrl + ")";
  }
  g_proFrameDirty = true;
  g_proBusy = false;
  vTaskDelete(nullptr);
}

inline void proRequest(const String& pathAndQuery) {
  if (g_proBusy) return;
  g_proBusy = true;
  String base = g_cfg.proProxyUrl;
  while (base.endsWith("/")) base.remove(base.length() - 1);
  String* arg = new String(base + pathAndQuery);
  if (xTaskCreatePinnedToCore(proTask, "pro_web", 6144, arg, 1, nullptr, 0) != pdPASS) {
    xTaskCreatePinnedToCoreWithCaps(proTask, "pro_web", 8192, arg, 1, nullptr, 0,
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
}

inline void proOpenUrl(const String& rawUrl) {
  String url = rawUrl; url.trim();
  if (!url.startsWith("http://") && !url.startsWith("https://")) {
    if (url.indexOf('.') < 0 || url.indexOf(' ') >= 0) {
      url = "https://www.google.com/search?q=" + urlEncode(url);
    } else {
      url = "https://" + url;
    }
  }
  g_currentUrl = url;
  proRequest("/frame?url=" + urlEncode(url));
}

inline void proClick(int x, int y)     { proRequest("/input?type=click&x=" + String(x) + "&y=" + String(y)); }
inline void proScroll(int dy)          { proRequest("/input?type=scroll&dy=" + String(dy)); }
inline void proTypeText(const String&q){ proRequest("/input?type=text&q=" + urlEncode(q)); }
inline void proBack()                  { proRequest("/input?type=back"); }
inline void proReload()                { proRequest("/frame"); }

// ============================================================================
// NATIVE AUTONOMOUS FETCH TASK (HTML + CSS + Micro-JS + RSS)
// ============================================================================
inline void fetchTask(void* param) {
  String* urlPtr = (String*)param;
  String input = *urlPtr;
  delete urlPtr;
  input.trim();

  String url = input;
  if (!url.startsWith("http://") && !url.startsWith("https://") && !url.startsWith("sd://") && !url.startsWith("app://")) {
    if (url.indexOf('.') < 0 || url.indexOf(' ') >= 0) {
      url = "https://html.duckduckgo.com/lite/?q=" + urlEncode(input);
    } else {
      url = "https://" + url;
    }
  }

  String title = url;
  String stats = "";
  String script = "";
  std::vector<WebBlock> blocks;
  uint32_t tStart = millis();

  if (url == "app://demo") {
    const char* demo = getBuiltInDemoHtml();
    parseFromString(demo, strlen(demo), url, title, blocks, script);
    stats = "NATIVO HTML+CSS+JS · " + String(blocks.size()) + " bloques · " + String(millis() - tStart) + " ms";
  } else if (url.startsWith("sd://")) {
    String sdPath = url.substring(5);
    if (!BoardHAL::g_state.sd_ok) {
      title = "MicroSD no detectada";
      WebBlock b; b.type = WebBlockType::PARAGRAPH;
      b.text = "Inserta una MicroSD FAT32 con archivos en /web/saved/, o abre app://demo para probar HTML+CSS+JS.";
      blocks.push_back(b);
    } else {
      bool sdExists;
      { BoardHAL::SdLockGuard sdGuard; sdExists = SD.exists(sdPath); }
      if (!sdExists) {
        title = "Archivo SD no encontrado";
        WebBlock b; b.type = WebBlockType::PARAGRAPH;
        b.text = "No existe: " + sdPath;
        blocks.push_back(b);
      } else {
        size_t sz = 0;
        parseFromSDFile(sdPath.c_str(), url, title, blocks, script, sz);
        stats = "LOCAL SD · " + String((unsigned)(sz / 1024)) + " KB · " + String(blocks.size()) + " bloques · " + String(millis() - tStart) + " ms";
      }
    }
  } else if (WiFi.status() != WL_CONNECTED) {
    title = "Sin conexión Wi-Fi";
    WebBlock b; b.type = WebBlockType::PARAGRAPH;
    b.text = "Conéctate a Wi-Fi en Ajustes -> Wi-Fi, o prueba app://demo (offline HTML+CSS+JS).";
    blocks.push_back(b);
    stats = "OFFLINE";
  } else {
    HTTPClient http;
    http.setTimeout(9000);
    http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
    http.setUserAgent("Mozilla/5.0 (compatible; MetroNet/2.0; ESP32-S3)");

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
          BoardHAL::SdLockGuard sdGuard; // keep hot-plug task out during cache write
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
            parseFromSDFile("/web/cache/page.raw", url, title, blocks, script, parsedSz);
            stats = "HTML+CSS+JS · " + String((unsigned)(totalBytes / 1024)) + " KB · " + String(blocks.size()) + " bloques · " + String(millis() - tStart) + " ms";
          } else {
            http.end();
            title = "Error de escritura en SD";
          }
        } else {
          StreamParserState parser;
          parser.baseUrl = url;
          uint8_t buf[1024];
          uint32_t t0 = millis();
          uint32_t lastRx = t0;
          while (totalBytes < 90000 && (millis() - t0) < 6500) {
            if (expectedLen > 0 && (int)totalBytes >= expectedLen) break;
            size_t avail = stream->available();
            if (avail > 0) {
              int r = stream->readBytes(buf, min(avail, sizeof(buf)));
              if (r > 0) {
                totalBytes += r; lastRx = millis();
                for (int i = 0; i < r; i++) parser.feedChar((char)buf[i]);
              }
            } else {
              if (!http.connected() || (totalBytes > 0 && (millis() - lastRx) > 900)) break;
              delay(5);
            }
          }
          parser.finish();
          http.end();
          title = parser.title.length() > 0 ? parser.title : url;
          blocks = std::move(parser.blocks);
          script = parser.scripts;
          stats = "RAM STREAM · " + String((unsigned)(totalBytes / 1024)) + " KB · " + String(blocks.size()) + " bloques · " + String(millis() - tStart) + " ms";
        }

        if (blocks.empty()) {
          WebBlock b; b.type = WebBlockType::PARAGRAPH;
          b.text = "(Esta página usa JavaScript pesado en cliente. Toca el botón rojo 'PRO' arriba para abrirla con Chromium real desde tu PC).";
          blocks.push_back(b);
        }
      } else {
        http.end();
        title = "Error HTTP " + String(code);
        WebBlock b; b.type = WebBlockType::PARAGRAPH;
        b.text = "No se pudo cargar " + url + " (código " + String(code) + "). Prueba activar 'PRO'.";
        blocks.push_back(b);
        stats = "HTTP " + String(code);
      }
    } else {
      title = "URL inválida";
      WebBlock b; b.type = WebBlockType::PARAGRAPH;
      b.text = "No se pudo abrir conexión hacia: " + url;
      blocks.push_back(b);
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
    g_pageScript = script;
    g_dirty      = true;
    xSemaphoreGive(g_mutex);
  }
  g_loading = false;
  vTaskDelete(nullptr);
}

inline void openUrl(const String& url) {
  ensureMutex();
  if (g_proMode && !url.startsWith("app://") && !url.startsWith("sd://")) {
    proOpenUrl(url);
    return;
  }
  if (g_loading) return;
  g_loading = true;
  NetServices::stopBleScan();
  String* arg = new String(url);
  if (xTaskCreatePinnedToCore(fetchTask, "metronet", 6144, arg, 1, nullptr, 0) != pdPASS) {
    xTaskCreatePinnedToCoreWithCaps(fetchTask, "metronet", 10240, arg, 1, nullptr, 0,
                                    MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
}

inline bool canGoBack() {
  return g_proMode || !g_history.empty();
}

inline void goBack() {
  ensureMutex();
  if (g_proMode) { proBack(); return; }
  if (g_loading) return;
  String prev = "";
  if (xSemaphoreTake(g_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
    if (!g_history.empty()) { prev = g_history.back(); g_history.pop_back(); }
    xSemaphoreGive(g_mutex);
  }
  if (prev.length() > 0) { g_currentUrl = ""; openUrl(prev); }
}

} // namespace WebEngine
