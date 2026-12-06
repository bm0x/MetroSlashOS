#pragma once
#include <Arduino.h>
#include <WiFi.h>
#include "esp_heap_caps.h"
#include <vector>
#include <map>

// ============================================================================
// METROSLASHOS MICRO-JS v1.0 — DETERMINISTIC EMBEDDED JAVASCRIPT ENGINE
// ============================================================================
// Zero external dependencies, runs cleanly inside PSRAM/heap with strict step
// limits (anti-infinite-loop guard) so untrusted web scripts can never freeze
// the ESP32-S3 UI!
//
// Supported JavaScript subset:
//  - let / var / const declarations & assignments (=, +=, -=, *=, /=, ++, --)
//  - Numbers (double), Strings ("..." / '...' / `...`), Booleans (true/false)
//  - Expressions: + - * / % == != === !== < <= > >= && || ! ( ... )
//  - Control flow: if (...) { ... } else { ... }, while (...) { ... }
//  - Functions: function foo(a, b) { ... return ...; } + calls
//  - Micro-DOM & System API:
//      document.getElementById("id").innerText / .textContent / .value
//      document.getElementById("id").style.color / .style.backgroundColor
//      alert("msg") / console.log(...) / openUrl("url") / location.href = "..."
//      Math.floor / Math.round / Math.abs / Math.min / Math.max / parseInt / String
//      sys.time() / sys.sram() / sys.psram() / sys.ip()
// ============================================================================

namespace MicroJS {

struct DomBridge {
  String (*getText)(const String& id) = nullptr;
  void   (*setText)(const String& id, const String& val) = nullptr;
  String (*getValue)(const String& id) = nullptr;
  void   (*setValue)(const String& id, const String& val) = nullptr;
  void   (*setStyle)(const String& id, const String& prop, const String& val) = nullptr;
  void   (*alertFn)(const String& msg) = nullptr;
  void   (*navFn)(const String& url) = nullptr;
  void   (*logFn)(const String& msg) = nullptr;
};

struct Val {
  enum Type : uint8_t { UNDEF = 0, NUM, STR, BOOL } type = UNDEF;
  double num = 0.0;
  String str;
  bool   b = false;

  static Val makeUndef()              { return Val{}; }
  static Val makeNum(double n)        { Val v; v.type = NUM; v.num = n; return v; }
  static Val makeBool(bool bb)        { Val v; v.type = BOOL; v.b = bb; return v; }
  static Val makeStr(const String& s) { Val v; v.type = STR; v.str = s; return v; }

  bool toBool() const {
    if (type == BOOL) return b;
    if (type == NUM)  return num != 0.0;
    if (type == STR)  return str.length() > 0;
    return false;
  }

  double toNum() const {
    if (type == NUM)  return num;
    if (type == BOOL) return b ? 1.0 : 0.0;
    if (type == STR)  return str.toDouble();
    return 0.0;
  }

  String toStr() const {
    if (type == STR)  return str;
    if (type == BOOL) return b ? "true" : "false";
    if (type == NUM) {
      if (fabs(num - floor(num)) < 1e-6 && fabs(num) < 1e12) {
        char buf[32];
        snprintf(buf, sizeof(buf), "%lld", (long long)llround(num));
        return String(buf);
      }
      char buf[32];
      snprintf(buf, sizeof(buf), "%.4g", num);
      return String(buf);
    }
    return "";
  }
};

struct FuncDef {
  std::vector<String> params;
  String body;
};

class Engine {
  std::map<String, Val>     m_vars;
  std::map<String, FuncDef> m_funcs;
  DomBridge                 m_dom;
  int                       m_steps = 0;
  static constexpr int      MAX_STEPS = 4000;
  bool                      m_returning = false;
  Val                       m_returnVal;

  const char* m_src = nullptr;
  size_t      m_len = 0;
  size_t      m_pos = 0;

  void skipWs() {
    while (m_pos < m_len) {
      char c = m_src[m_pos];
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { m_pos++; continue; }
      if (c == '/' && m_pos + 1 < m_len && m_src[m_pos + 1] == '/') {
        m_pos += 2;
        while (m_pos < m_len && m_src[m_pos] != '\n') m_pos++;
        continue;
      }
      if (c == '/' && m_pos + 1 < m_len && m_src[m_pos + 1] == '*') {
        m_pos += 2;
        while (m_pos + 1 < m_len && !(m_src[m_pos] == '*' && m_src[m_pos + 1] == '/')) m_pos++;
        if (m_pos + 1 < m_len) m_pos += 2;
        continue;
      }
      break;
    }
  }

  bool match(const char* tok) {
    skipWs();
    size_t n = strlen(tok);
    if (m_pos + n > m_len) return false;
    if (memcmp(m_src + m_pos, tok, n) != 0) return false;
    // Word boundary check for alphabetic keywords
    if (isalpha((unsigned char)tok[n - 1]) && m_pos + n < m_len) {
      char nxt = m_src[m_pos + n];
      if (isalnum((unsigned char)nxt) || nxt == '_' || nxt == '$') return false;
    }
    m_pos += n;
    return true;
  }

  bool peekChar(char ch) {
    skipWs();
    return (m_pos < m_len && m_src[m_pos] == ch);
  }

  String parseIdent() {
    skipWs();
    size_t start = m_pos;
    if (m_pos < m_len && (isalpha((unsigned char)m_src[m_pos]) || m_src[m_pos] == '_' || m_src[m_pos] == '$')) {
      m_pos++;
      while (m_pos < m_len && (isalnum((unsigned char)m_src[m_pos]) || m_src[m_pos] == '_' || m_src[m_pos] == '$')) m_pos++;
    }
    if (m_pos == start) return "";
    String out;
    out.concat(m_src + start, m_pos - start);
    return out;
  }

  String parseStringLit() {
    skipWs();
    if (m_pos >= m_len) return "";
    char q = m_src[m_pos++];
    String out;
    while (m_pos < m_len && m_src[m_pos] != q) {
      if (m_src[m_pos] == '\\' && m_pos + 1 < m_len) {
        m_pos++;
        char e = m_src[m_pos++];
        if (e == 'n') out += '\n';
        else if (e == 't') out += '\t';
        else out += e;
      } else {
        out += m_src[m_pos++];
      }
    }
    if (m_pos < m_len && m_src[m_pos] == q) m_pos++;
    return out;
  }

  String captureBlock() {
    skipWs();
    if (m_pos >= m_len || m_src[m_pos] != '{') return "";
    m_pos++;
    size_t start = m_pos;
    int depth = 1;
    while (m_pos < m_len && depth > 0) {
      char c = m_src[m_pos++];
      if (c == '"' || c == '\'' || c == '`') {
        while (m_pos < m_len && m_src[m_pos] != c) {
          if (m_src[m_pos] == '\\') m_pos++;
          if (m_pos < m_len) m_pos++;
        }
        if (m_pos < m_len) m_pos++;
      } else if (c == '{') depth++;
      else if (c == '}') depth--;
    }
    size_t end = (depth == 0) ? (m_pos - 1) : m_pos;
    String out;
    if (end > start) out.concat(m_src + start, end - start);
    return out;
  }

  std::vector<Val> parseArgList() {
    std::vector<Val> args;
    match("(");
    skipWs();
    while (m_pos < m_len && !peekChar(')')) {
      args.push_back(parseExpr());
      if (!match(",")) break;
    }
    match(")");
    return args;
  }

  Val callBuiltinOrFunc(const String& name, const std::vector<Val>& args) {
    if (name == "alert") {
      String msg = args.empty() ? "" : args[0].toStr();
      if (m_dom.alertFn) m_dom.alertFn(msg);
      return Val::makeUndef();
    }
    if (name == "openUrl") {
      if (!args.empty() && m_dom.navFn) m_dom.navFn(args[0].toStr());
      return Val::makeUndef();
    }
    if (name == "parseInt")   return Val::makeNum(args.empty() ? 0 : (double)args[0].toStr().toInt());
    if (name == "parseFloat") return Val::makeNum(args.empty() ? 0 : args[0].toNum());
    if (name == "Number")     return Val::makeNum(args.empty() ? 0 : args[0].toNum());
    if (name == "String")     return Val::makeStr(args.empty() ? "" : args[0].toStr());

    auto it = m_funcs.find(name);
    if (it != m_funcs.end()) {
      std::map<String, Val> saved;
      for (size_t i = 0; i < it->second.params.size(); i++) {
        const String& p = it->second.params[i];
        if (m_vars.count(p)) saved[p] = m_vars[p];
        m_vars[p] = (i < args.size()) ? args[i] : Val::makeUndef();
      }
      const char* oldSrc = m_src; size_t oldLen = m_len; size_t oldPos = m_pos;
      bool oldRet = m_returning; Val oldRetVal = m_returnVal;
      m_returning = false; m_returnVal = Val::makeUndef();

      execCode(it->second.body);
      Val res = m_returnVal;

      m_src = oldSrc; m_len = oldLen; m_pos = oldPos;
      m_returning = oldRet; m_returnVal = oldRetVal;
      for (const auto& p : it->second.params) {
        if (saved.count(p)) m_vars[p] = saved[p];
        else m_vars.erase(p);
      }
      return res;
    }
    return Val::makeUndef();
  }

  Val parsePrimary() {
    skipWs();
    if (m_pos >= m_len || ++m_steps > MAX_STEPS) return Val::makeUndef();
    char c = m_src[m_pos];

    if (c == '(') {
      m_pos++;
      Val v = parseExpr();
      match(")");
      return v;
    }
    if (c == '"' || c == '\'' || c == '`') {
      return Val::makeStr(parseStringLit());
    }
    if (isdigit((unsigned char)c) || (c == '.' && m_pos + 1 < m_len && isdigit((unsigned char)m_src[m_pos + 1]))) {
      size_t start = m_pos;
      while (m_pos < m_len && (isdigit((unsigned char)m_src[m_pos]) || m_src[m_pos] == '.')) m_pos++;
      String ns; ns.concat(m_src + start, m_pos - start);
      return Val::makeNum(ns.toDouble());
    }
    if (match("true"))  return Val::makeBool(true);
    if (match("false")) return Val::makeBool(false);
    if (match("null") || match("undefined")) return Val::makeUndef();

    String id = parseIdent();
    if (id.length() == 0) return Val::makeUndef();

    // Handle document.getElementById("id").prop / .style.prop
    if (id == "document" && match(".")) {
      String fn = parseIdent();
      if (fn == "getElementById" && peekChar('(')) {
        auto args = parseArgList();
        String elemId = args.empty() ? "" : args[0].toStr();
        if (match(".")) {
          String prop = parseIdent();
          if (prop == "style" && match(".")) {
            String sprop = parseIdent();
            if (match("=")) {
              Val rhs = parseExpr();
              if (m_dom.setStyle) m_dom.setStyle(elemId, sprop, rhs.toStr());
              return rhs;
            }
            return Val::makeUndef();
          }
          if (match("=")) {
            Val rhs = parseExpr();
            if ((prop == "innerText" || prop == "textContent" || prop == "innerHTML") && m_dom.setText) {
              m_dom.setText(elemId, rhs.toStr());
            } else if (prop == "value" && m_dom.setValue) {
              m_dom.setValue(elemId, rhs.toStr());
            }
            return rhs;
          }
          if (prop == "value" && m_dom.getValue) return Val::makeStr(m_dom.getValue(elemId));
          if ((prop == "innerText" || prop == "textContent") && m_dom.getText) return Val::makeStr(m_dom.getText(elemId));
        }
      }
      return Val::makeUndef();
    }

    // console.log(...)
    if (id == "console" && match(".")) {
      String fn = parseIdent();
      if (peekChar('(')) {
        auto args = parseArgList();
        String line;
        for (size_t i = 0; i < args.size(); i++) {
          if (i > 0) line += " ";
          line += args[i].toStr();
        }
        Serial.printf("[MicroJS] %s\n", line.c_str());
        if (m_dom.logFn) m_dom.logFn(line);
      }
      return Val::makeUndef();
    }

    // location.href = "..."
    if (id == "location" && match(".")) {
      String prop = parseIdent();
      if (prop == "href" && match("=")) {
        Val rhs = parseExpr();
        if (m_dom.navFn) m_dom.navFn(rhs.toStr());
        return rhs;
      }
      return Val::makeUndef();
    }

    // Math.*
    if (id == "Math" && match(".")) {
      String fn = parseIdent();
      if (peekChar('(')) {
        auto args = parseArgList();
        double a = args.empty() ? 0 : args[0].toNum();
        double b = args.size() > 1 ? args[1].toNum() : 0;
        if (fn == "floor") return Val::makeNum(floor(a));
        if (fn == "ceil")  return Val::makeNum(ceil(a));
        if (fn == "round") return Val::makeNum(round(a));
        if (fn == "abs")   return Val::makeNum(fabs(a));
        if (fn == "sqrt")  return Val::makeNum(a >= 0 ? sqrt(a) : 0);
        if (fn == "min")   return Val::makeNum(a < b ? a : b);
        if (fn == "max")   return Val::makeNum(a > b ? a : b);
        if (fn == "random")return Val::makeNum((double)(esp_random() % 10000) / 10000.0);
      }
      return Val::makeNum(0);
    }

    // sys.* (MetroSlashOS hardware telemetry API for local Web Apps!)
    if (id == "sys" && match(".")) {
      String fn = parseIdent();
      if (peekChar('(')) parseArgList();
      if (fn == "sram")  return Val::makeNum((double)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
      if (fn == "psram") return Val::makeNum((double)(ESP.getFreePsram() / 1024));
      if (fn == "ip")    return Val::makeStr(WiFi.status() == WL_CONNECTED ? WiFi.localIP().toString() : "0.0.0.0");
      if (fn == "millis")return Val::makeNum((double)millis());
      if (fn == "time") {
        time_t now = time(nullptr);
        struct tm ti;
        if (localtime_r(&now, &ti)) {
          char tb[16];
          snprintf(tb, sizeof(tb), "%02d:%02d:%02d", ti.tm_hour, ti.tm_min, ti.tm_sec);
          return Val::makeStr(tb);
        }
        return Val::makeStr("00:00:00");
      }
      return Val::makeUndef();
    }

    // Function call
    if (peekChar('(')) {
      auto args = parseArgList();
      return callBuiltinOrFunc(id, args);
    }

    // Postfix ++ / --
    if (match("++")) {
      Val cur = m_vars[id];
      m_vars[id] = Val::makeNum(cur.toNum() + 1.0);
      return cur;
    }
    if (match("--")) {
      Val cur = m_vars[id];
      m_vars[id] = Val::makeNum(cur.toNum() - 1.0);
      return cur;
    }

    // Compound or direct assignment
    if (match("+=")) {
      Val rhs = parseExpr();
      Val lhs = m_vars[id];
      m_vars[id] = (lhs.type == Val::STR || rhs.type == Val::STR)
                   ? Val::makeStr(lhs.toStr() + rhs.toStr())
                   : Val::makeNum(lhs.toNum() + rhs.toNum());
      return m_vars[id];
    }
    if (match("-=")) { Val r = parseExpr(); m_vars[id] = Val::makeNum(m_vars[id].toNum() - r.toNum()); return m_vars[id]; }
    if (match("*=")) { Val r = parseExpr(); m_vars[id] = Val::makeNum(m_vars[id].toNum() * r.toNum()); return m_vars[id]; }
    if (match("/=")) { Val r = parseExpr(); double d = r.toNum(); m_vars[id] = Val::makeNum(d != 0 ? m_vars[id].toNum() / d : 0); return m_vars[id]; }
    if (peekChar('=') && !(m_pos + 1 < m_len && m_src[m_pos + 1] == '=')) {
      m_pos++;
      Val rhs = parseExpr();
      m_vars[id] = rhs;
      return rhs;
    }

    // String .length property
    Val v = m_vars.count(id) ? m_vars[id] : Val::makeUndef();
    if (match(".")) {
      String prop = parseIdent();
      if (prop == "length") return Val::makeNum((double)v.toStr().length());
      if (prop == "toUpperCase" && peekChar('(')) { parseArgList(); String s = v.toStr(); s.toUpperCase(); return Val::makeStr(s); }
      if (prop == "toLowerCase" && peekChar('(')) { parseArgList(); String s = v.toStr(); s.toLowerCase(); return Val::makeStr(s); }
    }
    return v;
  }

  Val parseUnary() {
    if (match("!")) return Val::makeBool(!parseUnary().toBool());
    if (match("-")) return Val::makeNum(-parseUnary().toNum());
    if (match("+")) return Val::makeNum(parseUnary().toNum());
    return parsePrimary();
  }

  Val parseMul() {
    Val v = parseUnary();
    while (m_steps < MAX_STEPS) {
      if (match("*"))      v = Val::makeNum(v.toNum() * parseUnary().toNum());
      else if (match("/")) { double d = parseUnary().toNum(); v = Val::makeNum(d != 0 ? v.toNum() / d : 0); }
      else if (match("%")) { long long d = (long long)parseUnary().toNum(); v = Val::makeNum(d != 0 ? (double)((long long)v.toNum() % d) : 0); }
      else break;
    }
    return v;
  }

  Val parseAdd() {
    Val v = parseMul();
    while (m_steps < MAX_STEPS) {
      if (match("+")) {
        Val r = parseMul();
        if (v.type == Val::STR || r.type == Val::STR) v = Val::makeStr(v.toStr() + r.toStr());
        else v = Val::makeNum(v.toNum() + r.toNum());
      } else if (match("-")) {
        v = Val::makeNum(v.toNum() - parseMul().toNum());
      } else break;
    }
    return v;
  }

  Val parseCmp() {
    Val v = parseAdd();
    while (m_steps < MAX_STEPS) {
      if (match("<="))      v = Val::makeBool(v.toNum() <= parseAdd().toNum());
      else if (match(">=")) v = Val::makeBool(v.toNum() >= parseAdd().toNum());
      else if (match("<"))  v = Val::makeBool(v.toNum() <  parseAdd().toNum());
      else if (match(">"))  v = Val::makeBool(v.toNum() >  parseAdd().toNum());
      else if (match("===") || match("==")) {
        Val r = parseAdd();
        v = Val::makeBool(v.type == Val::STR || r.type == Val::STR ? v.toStr() == r.toStr() : fabs(v.toNum() - r.toNum()) < 1e-9);
      } else if (match("!==") || match("!=")) {
        Val r = parseAdd();
        v = Val::makeBool(v.type == Val::STR || r.type == Val::STR ? v.toStr() != r.toStr() : fabs(v.toNum() - r.toNum()) >= 1e-9);
      } else break;
    }
    return v;
  }

  Val parseLogic() {
    Val v = parseCmp();
    while (m_steps < MAX_STEPS) {
      if (match("&&"))      { Val r = parseCmp(); v = Val::makeBool(v.toBool() && r.toBool()); }
      else if (match("||")) { Val r = parseCmp(); v = Val::makeBool(v.toBool() || r.toBool()); }
      else break;
    }
    return v;
  }

  Val parseExpr() {
    return parseLogic();
  }

  void parseStmt() {
    skipWs();
    if (m_pos >= m_len || m_returning || ++m_steps > MAX_STEPS) return;
    if (match(";")) return;

    if (match("let") || match("var") || match("const")) {
      String id = parseIdent();
      if (match("=")) m_vars[id] = parseExpr();
      else            m_vars[id] = Val::makeUndef();
      match(";");
      return;
    }

    if (match("function")) {
      String fname = parseIdent();
      FuncDef def;
      match("(");
      while (m_pos < m_len && !peekChar(')')) {
        String p = parseIdent();
        if (p.length()) def.params.push_back(p);
        if (!match(",")) break;
      }
      match(")");
      def.body = captureBlock();
      if (fname.length()) m_funcs[fname] = def;
      return;
    }

    if (match("return")) {
      if (!peekChar(';') && !peekChar('}')) m_returnVal = parseExpr();
      else m_returnVal = Val::makeUndef();
      m_returning = true;
      match(";");
      return;
    }

    if (match("if")) {
      match("(");
      bool cond = parseExpr().toBool();
      match(")");
      String thenCode = peekChar('{') ? captureBlock() : "";
      if (thenCode.length() == 0) {
        if (cond) parseStmt();
        else { while (m_pos < m_len && m_src[m_pos] != ';' && m_src[m_pos] != '\n') m_pos++; match(";"); }
      } else if (cond) {
        execSub(thenCode);
      }
      if (match("else")) {
        String elseCode = peekChar('{') ? captureBlock() : "";
        if (elseCode.length() == 0) {
          if (!cond) parseStmt();
          else { while (m_pos < m_len && m_src[m_pos] != ';' && m_src[m_pos] != '\n') m_pos++; match(";"); }
        } else if (!cond) {
          execSub(elseCode);
        }
      }
      return;
    }

    if (match("while")) {
      match("(");
      size_t condStart = m_pos;
      int depth = 1;
      while (m_pos < m_len && depth > 0) {
        if (m_src[m_pos] == '(') depth++;
        else if (m_src[m_pos] == ')') depth--;
        if (depth > 0) m_pos++;
      }
      String condStr; condStr.concat(m_src + condStart, m_pos - condStart);
      match(")");
      String body = captureBlock();
      int iter = 0;
      while (iter++ < 200 && !m_returning && m_steps < MAX_STEPS) {
        if (!evalExprStr(condStr).toBool()) break;
        execSub(body);
      }
      return;
    }

    size_t before = m_pos;
    parseExpr();
    match(";");
    if (m_pos == before && m_pos < m_len) m_pos++; // Guard against unknown syntax
  }

  void execSub(const String& code) {
    const char* oldSrc = m_src; size_t oldLen = m_len; size_t oldPos = m_pos;
    execCode(code);
    m_src = oldSrc; m_len = oldLen; m_pos = oldPos;
  }

  Val evalExprStr(const String& expr) {
    const char* oldSrc = m_src; size_t oldLen = m_len; size_t oldPos = m_pos;
    m_src = expr.c_str(); m_len = expr.length(); m_pos = 0;
    Val v = parseExpr();
    m_src = oldSrc; m_len = oldLen; m_pos = oldPos;
    return v;
  }

  void execCode(const String& code) {
    m_src = code.c_str();
    m_len = code.length();
    m_pos = 0;
    while (m_pos < m_len && !m_returning && m_steps < MAX_STEPS) {
      parseStmt();
      skipWs();
    }
  }

public:
  void setDom(const DomBridge& dom) { m_dom = dom; }

  void reset() {
    m_vars.clear();
    m_funcs.clear();
    m_steps = 0;
    m_returning = false;
  }

  void run(const String& code) {
    if (code.length() == 0) return;
    m_steps = 0;
    m_returning = false;
    execCode(code);
  }
};

} // namespace MicroJS
