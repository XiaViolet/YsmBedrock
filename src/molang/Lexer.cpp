#include "molang/MolangInternal.h"

#include <cctype>
#include <cmath>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <utility>

namespace ysm {

MolangLexer::MolangLexer(std::string text) : source(std::move(text)) { next(); }

[[noreturn]] void MolangLexer::fail(std::string const& message) { throw std::runtime_error("Molang at " + std::to_string(cursor) + ": " + message); }

void MolangLexer::next() {
    while (true) {
        while (cursor < source.size() && std::isspace(static_cast<unsigned char>(source[cursor]))) ++cursor;
        if (cursor == 0 && source.starts_with("\xEF\xBB\xBF")) { cursor = 3; continue; }
        if (source.compare(cursor, 2, "//") == 0) {
            auto end = source.find('\n', cursor + 2);
            cursor = end == std::string::npos ? source.size() : end + 1;
            continue;
        }
        if (source.compare(cursor, 2, "/*") == 0) {
            auto end = source.find("*/", cursor + 2);
            if (end == std::string::npos) fail("Unterminated comment");
            cursor = end + 2;
            continue;
        }
        break;
    }
    if (cursor == source.size()) { kind = TokenKind::End; token.clear(); return; }
    char c = source[cursor];
    if (std::isdigit(static_cast<unsigned char>(c)) || (c == '.' && cursor + 1 < source.size() && std::isdigit(static_cast<unsigned char>(source[cursor + 1])))) {
        char* end;
        numeric = std::strtod(source.c_str() + cursor, &end);
        cursor = static_cast<std::size_t>(end - source.c_str());
        if (!std::isfinite(numeric)) fail("Non-finite number");
        kind = TokenKind::Number; return;
    }
    if (c == '\'' || c == '"') {
        ++cursor; token.clear();
        while (cursor < source.size() && source[cursor] != c) {
            char value = source[cursor++];
            if (value == '\\' && cursor < source.size()) value = source[cursor++];
            token += value;
        }
        if (cursor == source.size()) fail("Unterminated string");
        ++cursor; kind = TokenKind::String; return;
    }
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
        auto start = cursor++;
        while (cursor < source.size()) {
            char ch = source[cursor];
            if (!std::isalnum(static_cast<unsigned char>(ch)) && ch != '_' && ch != '.') break;
            ++cursor;
        }
        token = MolangContext::canonical(source.substr(start, cursor - start)); kind = TokenKind::Name; return;
    }
    kind = TokenKind::Symbol;
    token = source.substr(cursor++, 1);
    if (cursor < source.size()) {
        auto pair = token + source[cursor];
        if (pair == "&&" || pair == "||" || pair == "==" || pair == "!=" || pair == "<=" || pair == ">=" || pair == "??" || pair == "+=" || pair == "-=" || pair == "*=" || pair == "/=" || pair == "->") { token = pair; ++cursor; }
    }
}
}
