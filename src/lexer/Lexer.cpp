#include "lexer/Lexer.h"
#include <iostream>
#include <stdexcept>
#include <cctype>
#include <cmath>

std::unordered_map<std::string, TokenType> Lexer::keywords = {
    {"out", TokenType::OUT},
    {"in", TokenType::IN},
    {"when", TokenType::WHEN},
    {"other", TokenType::OTHER},
    {"repeat", TokenType::REPEAT},
    {"to", TokenType::TO},
    {"step", TokenType::STEP},
    {"while", TokenType::WHILE},
    {"use", TokenType::USE},
    {"task", TokenType::TASK},
    {"decorator", TokenType::DECORATOR_KW},
    {"give", TokenType::GIVE},
    {"escape", TokenType::ESCAPE},
    {"skip", TokenType::SKIP},
    {"get", TokenType::GET},
    {"match", TokenType::MATCH},
    {"async", TokenType::ASYNC},
    {"await", TokenType::AWAIT},
    {"test", TokenType::TEST},
    {"and", TokenType::AND},
    {"or", TokenType::OR},
    {"not", TokenType::NOT},
    {"true", TokenType::TRUE},
    {"false", TokenType::FALSE},
    {"yes", TokenType::TRUE},
    {"no", TokenType::FALSE},
    {"nil", TokenType::NIL},
    {"async", TokenType::ASYNC},
    {"await", TokenType::AWAIT},
    // OOP keywords
    {"model", TokenType::MODEL},
    {"init", TokenType::INIT},
    {"self", TokenType::SELF},
    {"hidden", TokenType::HIDDEN},
    {"shown", TokenType::SHOWN},
    {"extends", TokenType::EXTENDS},
    {"struct", TokenType::STRUCT},
    {"enum", TokenType::ENUM},
    {"new", TokenType::NEW},
    {"super", TokenType::SUPER},
    {"static", TokenType::STATIC},
    {"interface", TokenType::INTERFACE},
    {"implements", TokenType::IMPLEMENTS},
    {"try", TokenType::TRY},
    {"catch", TokenType::CATCH},
    {"throw", TokenType::THROW},
    {"finally", TokenType::FINALLY},
    {"export", TokenType::EXPORT},
    {"requires", TokenType::REQUIRES},
    {"ensures", TokenType::ENSURES}
};

Lexer::Lexer(const std::string& source, const std::string& filename) : source(source), filename(filename) {}

std::vector<Token> Lexer::tokenize() {
    while (!isAtEnd()) {
        start = current;
        scanToken();
    }
    
    tokens.push_back(Token(TokenType::END_OF_FILE, "", line, column, filename));
    return tokens;
}

bool Lexer::isAtEnd() const {
    return current >= source.length();
}

char Lexer::advance() {
    if (isAtEnd()) return '\0';
    char c = source[current++];
    if (c == '\n') {
        line++;
        column = 1;
    } else {
        column++;
    }
    return c;
}

char Lexer::peek() const {
    if (isAtEnd()) return '\0';
    return source[current];
}

char Lexer::peekNext() const {
    if (current + 1 >= source.length()) return '\0';
    return source[current + 1];
}

bool Lexer::match(char expected) {
    if (isAtEnd()) return false;
    if (source[current] != expected) return false;
    advance();
    return true;
}

void Lexer::scanToken() {
    char c = advance();
    
    switch (c) {
        case '(': openParens++; addToken(TokenType::LPAREN); break;
        case ')': if (openParens > 0) openParens--; addToken(TokenType::RPAREN); break;
        case '[': openBrackets++; addToken(TokenType::LBRACKET); break;
        case ']': if (openBrackets > 0) openBrackets--; addToken(TokenType::RBRACKET); break;
        case '{': addToken(TokenType::LBRACE); break;
        case '}': addToken(TokenType::RBRACE); break;
        case ',': addToken(TokenType::COMMA); break;
        case '.':
            if (match('.')) {
                if (match('.')) {
                    addToken(TokenType::ELLIPSIS);
                } else {
                    error("Invalid token '..'");
                }
            } else {
                addToken(TokenType::DOT);
            }
            break;
        case ':': addToken(TokenType::COLON); break;
        case '@':
            addToken(TokenType::AT);
            break;
        case '?':
            if (match('?')) {
                addToken(TokenType::QUESTION_QUESTION);
            } else if (match('.')) {
                addToken(TokenType::QUESTION_DOT);
            } else {
                addToken(TokenType::QUESTION_MARK);
            }
            break;
        case '+':
            if (match('=')) {
                addToken(TokenType::PLUS_EQUAL);
            } else {
                addToken(TokenType::PLUS);
            }
            break;
        case '-':
            if (match('=')) {
                addToken(TokenType::MINUS_EQUAL);
            } else if (match('>')) {
                addToken(TokenType::ARROW);
            } else {
                addToken(TokenType::MINUS);
            }
            break;
        case '*':
            if (match('*')) {
                if (match('=')) {
                    addToken(TokenType::STAR_STAR_EQUAL);
                } else {
                    addToken(TokenType::STAR_STAR);
                }
            } else if (match('=')) {
                addToken(TokenType::STAR_EQUAL);
            } else {
                addToken(TokenType::STAR);
            }
            break;
        case '/':
            if (match('/')) {
                skipLineComment();
            } else if (match('*')) {
                skipBlockComment();
            } else if (match('=')) {
                addToken(TokenType::SLASH_EQUAL);
            } else {
                addToken(TokenType::SLASH);
            }
            break;
        case '%': addToken(TokenType::PERCENT); break;
        case '=':
            if (match('=')) {
                addToken(TokenType::EQUAL_EQUAL);
            } else if (match('>')) {
                addToken(TokenType::ARROW);
            } else {
                addToken(TokenType::EQUAL);
            }
            break;
        case '!':
            if (match('=')) {
                addToken(TokenType::BANG_EQUAL);
            } else {
                addToken(TokenType::BANG);
            }
            break;
        case '<':
            if (match('<')) {
                addToken(TokenType::LSHIFT);
            } else if (match('=')) {
                addToken(TokenType::LESS_EQUAL);
            } else {
                addToken(TokenType::LESS);
            }
            break;
        case '>':
            if (match('>')) {
                addToken(TokenType::RSHIFT);
            } else if (match('=')) {
                addToken(TokenType::GREATER_EQUAL);
            } else {
                addToken(TokenType::GREATER);
            }
            break;
        case '&':
            addToken(TokenType::AMPERSAND);
            break;
        case '|':
            addToken(TokenType::PIPE);
            break;
        case '^':
            addToken(TokenType::CARET);
            break;
        case '~':
            addToken(TokenType::TILDE);
            break;
        case '#':
            skipLineComment();
            break;
        case '\n': {
            if (openParens > 0 || openBrackets > 0) {
                break; // Ignore newline inside parens/brackets
            }
            if (!tokens.empty()) {
                TokenType lastType = tokens.back().type;
                if (lastType == TokenType::PLUS ||
                    lastType == TokenType::MINUS ||
                    lastType == TokenType::STAR ||
                    lastType == TokenType::STAR_STAR ||
                    lastType == TokenType::SLASH ||
                    lastType == TokenType::PERCENT ||
                    lastType == TokenType::EQUAL_EQUAL ||
                    lastType == TokenType::BANG_EQUAL ||
                    lastType == TokenType::LESS ||
                    lastType == TokenType::LESS_EQUAL ||
                    lastType == TokenType::GREATER ||
                    lastType == TokenType::GREATER_EQUAL ||
                    lastType == TokenType::AND ||
                    lastType == TokenType::OR ||
                    lastType == TokenType::COMMA ||
                    lastType == TokenType::DOT ||
                    lastType == TokenType::EQUAL ||
                    lastType == TokenType::PLUS_EQUAL ||
                    lastType == TokenType::MINUS_EQUAL ||
                    lastType == TokenType::STAR_EQUAL ||
                    lastType == TokenType::STAR_STAR_EQUAL ||
                    lastType == TokenType::SLASH_EQUAL ||
                    lastType == TokenType::AMPERSAND ||
                    lastType == TokenType::PIPE ||
                    lastType == TokenType::CARET ||
                    lastType == TokenType::LSHIFT ||
                    lastType == TokenType::RSHIFT ||
                    lastType == TokenType::ARROW) {
                    break; // Implicit continuation after operator
                }
            }
            addToken(TokenType::NEWLINE);
            break;
        }
        case ';':
            // ';' is an OPTIONAL statement terminator. SYNTAX.md has documented
            // it since the beginning, but the lexer had no case for it, so it
            // fell through to the default branch and every use was rejected with
            // "Unexpected character: ;".
            //
            // The parser separates statements on NEWLINE, so emitting a NEWLINE
            // here IS the semantics: `a = 1; b = 2` becomes indistinguishable
            // from the same two statements on separate lines. Emitted directly
            // rather than falling into the '\n' case, which suppresses the token
            // after a trailing operator for implicit line continuation -- a
            // semicolon is explicit and should never be swallowed.
            addToken(TokenType::NEWLINE);
            break;
        case ' ':
        case '\r':
        case '\t':
            // Ignore whitespace (except newlines)
            break;
        case '"':
        case '\'':
            scanString();
            break;
        case '`':
            scanInterpolatedString();
            break;
        default:
            if (isDigit(c)) {
                if (c == '0' && (peek() == 'x' || peek() == 'X')) {
                    advance(); // Consume 'x'
                    scanHexNumber();
                } else if (c == '0' && (peek() == 'b' || peek() == 'B')) {
                    advance(); // Consume 'b'
                    scanBinaryNumber();
                } else {
                    scanNumber();
                }
            } else if (isAlpha(c)) {
                scanIdentifier();
            } else {
                error("Unexpected character: " + std::string(1, c));
            }
            break;
    }
}

void Lexer::addToken(TokenType type) {
    std::string text = source.substr(start, current - start);
    tokens.push_back(Token(type, text, line, column - (int)(current - start), filename));
}

void Lexer::addToken(TokenType type, double value) {
    std::string text = source.substr(start, current - start);
    tokens.push_back(Token(type, text, value, line, column - (int)(current - start), filename));
}

void Lexer::addToken(TokenType type, long long value) {
    std::string text = source.substr(start, current - start);
    tokens.push_back(Token(type, text, value, line, column - (int)(current - start), filename));
}

void Lexer::addToken(TokenType type, const std::string& value) {
    std::string text = source.substr(start, current - start);
    tokens.push_back(Token(type, text, value, line, column - (int)(current - start), filename));
}

void Lexer::addToken(TokenType type, bool value) {
    std::string text = source.substr(start, current - start);
    tokens.push_back(Token(type, text, value, line, column - (int)(current - start), filename));
}

void Lexer::scanString() {
    char quote = source[start];
    std::string value;
    int startLine = line;
    int startColumn = column - 1;
    
    bool isMultiline = false;
    if (quote == '"' && peek() == '"' && peekNext() == '"') {
        isMultiline = true;
        advance(); // consume 2nd quote
        advance(); // consume 3rd quote
    }
    
    while (!isAtEnd()) {
        if (isMultiline) {
            if (peek() == '"' && peekNext() == '"' && current + 2 < source.length() && source[current + 2] == '"') {
                break;
            }
        } else {
            if (peek() == quote) break;
            if (peek() == '\n') {
                error("Unterminated string");
                return;
            }
        }
        
        if (peek() == '\\' && !isAtEnd()) {
            int escapeLine = line;
            int escapeColumn = column;
            advance();
            if (isAtEnd()) {
                // Reached end of file mid-escape. For a multiline string this
                // could be many lines past where the string opened, and the
                // current position may not even have a source line to show --
                // point back at the opening quote instead.
                error("Unterminated string -- no closing quote found", startLine, startColumn);
                return;
            }
            char escaped = advance();
            switch (escaped) {
                case 'n': value += '\n'; break;
                case 't': value += '\t'; break;
                case 'r': value += '\r'; break;
                case '0': value += '\0'; break;
                case '\\': value += '\\'; break;
                case '"': value += '"'; break;
                case '\'': value += '\''; break;
                case 'x': {
                    if (source.length() - current < 2) {
                        error("Malformed string escape: expected 2 hexadecimal digits after '\\x'",
                              escapeLine, escapeColumn);
                        return;
                    }
                    std::string hex = source.substr(current, 2);
                    if (!std::isxdigit(static_cast<unsigned char>(hex[0])) ||
                        !std::isxdigit(static_cast<unsigned char>(hex[1]))) {
                        error("Malformed string escape '\\x" + hex +
                              "': expected 2 hexadecimal digits",
                              escapeLine, escapeColumn);
                        return;
                    }
                    current += 2;
                    column += 2;
                    unsigned int codePoint = 0;
                    for (char digit : hex) {
                        codePoint = codePoint * 16 +
                            static_cast<unsigned int>(std::isdigit(static_cast<unsigned char>(digit))
                                ? digit - '0'
                                : std::tolower(static_cast<unsigned char>(digit)) - 'a' + 10);
                    }
                    value += static_cast<char>(codePoint);
                    break;
                }
                case 'u': {
                    // Was entirely unhandled -- fell into the `default`
                    // branch below, which keeps only the 'u' itself and
                    // drops the backslash, so \u0041 silently became the
                    // literal text "u0041" instead of "A" (or an error).
                    // \x (above) was already supported; this closes the
                    // same gap for \uXXXX, encoded as UTF-8 since EZ
                    // strings are UTF-8 byte sequences.
                    if (source.length() - current < 4) {
                        error("Malformed string escape: expected 4 hexadecimal digits after '\\u'",
                              escapeLine, escapeColumn);
                        return;
                    }
                    std::string hex = source.substr(current, 4);
                    unsigned long cp = 0;
                    for (char digit : hex) {
                        if (!std::isxdigit(static_cast<unsigned char>(digit))) {
                            error("Malformed string escape '\\u" + hex +
                                  "': expected 4 hexadecimal digits",
                                  escapeLine, escapeColumn);
                            return;
                        }
                        cp = cp * 16 +
                            static_cast<unsigned long>(std::isdigit(static_cast<unsigned char>(digit))
                                ? digit - '0'
                                : std::tolower(static_cast<unsigned char>(digit)) - 'a' + 10);
                    }
                    if (cp >= 0xD800 && cp <= 0xDFFF) {
                        if (cp > 0xDBFF || source.length() - current < 10 ||
                            source[current + 4] != '\\' || source[current + 5] != 'u') {
                            error("Malformed string escape '\\u" + hex +
                                  "': expected a high/low surrogate pair",
                                  escapeLine, escapeColumn);
                            return;
                        }
                        std::string lowHex = source.substr(current + 6, 4);
                        unsigned long low = 0;
                        for (char lowDigit : lowHex) {
                            if (!std::isxdigit(static_cast<unsigned char>(lowDigit))) {
                                error("Malformed Unicode surrogate pair: '\\u" + lowHex +
                                      "' is not a 4-digit hexadecimal escape",
                                      escapeLine, escapeColumn);
                                return;
                            }
                            low = low * 16 +
                                static_cast<unsigned long>(std::isdigit(static_cast<unsigned char>(lowDigit))
                                    ? lowDigit - '0'
                                    : std::tolower(static_cast<unsigned char>(lowDigit)) - 'a' + 10);
                        }
                        if (low < 0xDC00 || low > 0xDFFF) {
                            error("Malformed Unicode surrogate pair: expected a low surrogate after '\\u" +
                                  hex + "'", escapeLine, escapeColumn);
                            return;
                        }
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                        current += 10;
                        column += 10;
                    } else {
                        current += 4;
                        column += 4;
                    }
                    if (cp <= 0x7F) {
                        value += static_cast<char>(cp);
                    } else if (cp <= 0x7FF) {
                        value += static_cast<char>(0xC0 | (cp >> 6));
                        value += static_cast<char>(0x80 | (cp & 0x3F));
                    } else if (cp <= 0xFFFF) {
                        value += static_cast<char>(0xE0 | (cp >> 12));
                        value += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                        value += static_cast<char>(0x80 | (cp & 0x3F));
                    } else {
                        value += static_cast<char>(0xF0 | (cp >> 18));
                        value += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
                        value += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                        value += static_cast<char>(0x80 | (cp & 0x3F));
                    }
                    break;
                }
                default: value += escaped; break;
            }
        } else {
            value += advance();
        }
    }
    
    if (isAtEnd()) {
        // Same reasoning as above: for a multiline string in particular, the
        // opening """ may be far above wherever the file actually ends, so
        // report there instead of at (or past) EOF.
        error("Unterminated string -- no closing quote found before end of file", startLine, startColumn);
        return;
    }
    
    if (isMultiline) {
        advance(); advance(); advance(); // consume closing """
    } else {
        advance(); // consume closing quote
    }
    
    addToken(TokenType::STRING, value);
}

void Lexer::scanNumber() {
    bool isFloat = false;
    while (isDigit(peek())) advance();
    
    // Look for decimal part
    if (peek() == '.' && isDigit(peekNext())) {
        isFloat = true;
        advance(); // Consume '.'
        while (isDigit(peek())) advance();
    }
    
    // Look for exponent part
    if (peek() == 'e' || peek() == 'E') {
        isFloat = true;
        int exponentColumn = column;
        advance(); // Consume 'e'
        if (peek() == '+' || peek() == '-') advance();
        if (!isDigit(peek())) {
            error("Malformed numeric literal: expected digits after exponent",
                  line, exponentColumn);
            return;
        }
        while (isDigit(peek())) advance();
    }
    
    if (isAlpha(peek()) || peek() == '_') {
        error("Malformed numeric literal: unexpected character '" +
              std::string(1, peek()) + "' after number", line, column);
        return;
    }

    std::string text = source.substr(start, current - start);
    try {
        if (isFloat) {
            double value = std::stod(text);
            if (!std::isfinite(value)) {
                error("Numeric literal is outside the supported range",
                      line, column - static_cast<int>(text.size()));
                return;
            }
            addToken(TokenType::NUMBER, value);
        } else {
            try {
                addToken(TokenType::NUMBER, std::stoll(text));
            } catch (const std::out_of_range&) {
                double value = std::stod(text);
                if (!std::isfinite(value)) {
                    error("Numeric literal is outside the supported range",
                          line, column - static_cast<int>(text.size()));
                    return;
                }
                addToken(TokenType::NUMBER, value);
            }
        }
    } catch (const std::out_of_range&) {
        error("Numeric literal is outside the supported range",
              line, column - static_cast<int>(text.size()));
    } catch (const std::exception&) {
        error("Malformed numeric literal '" + text + "'",
              line, column - static_cast<int>(text.size()));
    }
}

void Lexer::scanHexNumber() {
    while (std::isxdigit(static_cast<unsigned char>(peek()))) advance();
    std::string text = source.substr(start + 2, current - (start + 2)); // Skip 0x
    if (text.empty()) {
        error("Malformed hexadecimal literal: expected digits after '0x'",
              line, column - 2);
        return;
    }
    if (isAlphaNumeric(peek()) || peek() == '_') {
        error("Malformed hexadecimal literal: invalid digit '" +
              std::string(1, peek()) + "'", line, column);
        return;
    }
    try {
        unsigned long long value = std::stoull(text, nullptr, 16);
        // Preserve the established two's-complement interpretation of
        // 64-bit hex literals whose high bit is set (e.g. 0xFFFFFFFFFFFFFFFF).
        addToken(TokenType::NUMBER, static_cast<long long>(value));
    } catch (const std::exception&) {
        error("Hexadecimal literal is outside the supported integer range",
              line, column - static_cast<int>(text.size()) - 2);
    }
}

void Lexer::scanBinaryNumber() {
    while (peek() == '0' || peek() == '1') advance();
    std::string text = source.substr(start + 2, current - (start + 2)); // Skip 0b
    if (text.empty()) {
        error("Malformed binary literal: expected digits after '0b'",
              line, column - 2);
        return;
    }
    if (isAlphaNumeric(peek()) || peek() == '_') {
        error("Malformed binary literal: invalid digit '" +
              std::string(1, peek()) + "'", line, column);
        return;
    }
    try {
        unsigned long long value = std::stoull(text, nullptr, 2);
        addToken(TokenType::NUMBER, static_cast<long long>(value));
    } catch (const std::exception&) {
        error("Binary literal is outside the supported integer range",
              line, column - static_cast<int>(text.size()) - 2);
    }
}

void Lexer::scanIdentifier() {
    while (isAlphaNumeric(peek())) advance();
    
    std::string text = source.substr(start, current - start);
    
    auto it = keywords.find(text);
    if (it != keywords.end()) {
        TokenType type = it->second;
        if (type == TokenType::TRUE) {
            addToken(type, true);
        } else if (type == TokenType::FALSE) {
            addToken(type, false);
        } else {
            addToken(type);
        }
    } else {
        // Check for raw string prefix: r"..." or r'...'
        if (text == "r" && (peek() == '"' || peek() == '\'')) {
            start = current; // Move start past 'r'
            scanRawString();
            return;
        }
        addToken(TokenType::IDENTIFIER);
    }
}

void Lexer::scanRawString() {
    int startLine = line;
    int startColumn = column;
    char quote = advance(); // Consume '"' or '\''
    std::string value;
    
    while (!isAtEnd() && peek() != quote) {
        if (peek() == '\n') {
            line++;
            column = 1;
        }
        value += advance();
    }
    
    if (isAtEnd()) {
        // Raw strings can span many lines; report at the opening quote
        // rather than wherever the file ran out, which may be well past it.
        error("Unterminated raw string -- no closing quote found before end of file", startLine, startColumn);
        return;
    }
    
    advance(); // Consume closing quote
    addToken(TokenType::STRING, value);
}

void Lexer::skipLineComment() {
    while (!isAtEnd() && peek() != '\n') {
        advance();
    }
}

void Lexer::skipBlockComment() {
    int startLine = line;
    int startColumn = column - 2; // back up over the already-consumed '/*'
    int nesting = 1;
    while (!isAtEnd() && nesting > 0) {
        if (peek() == '/' && peekNext() == '*') {
            advance();
            advance();
            nesting++;
        } else if (peek() == '*' && peekNext() == '/') {
            advance();
            advance();
            nesting--;
        } else {
            advance();
        }
    }
    
    if (nesting > 0) {
        // A block comment can span the whole rest of the file; point at
        // where it opened rather than at EOF, which is often past any
        // line that actually exists in the source.
        error("Unterminated block comment -- no matching '*/' found before end of file", startLine, startColumn);
    }
}

bool Lexer::isDigit(char c) const {
    return c >= '0' && c <= '9';
}

bool Lexer::isAlpha(char c) const {
    return (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') ||
           c == '_';
}

bool Lexer::isAlphaNumeric(char c) const {
    return isAlpha(c) || isDigit(c);
}

#include "vm/BytecodeVM.h"

void Lexer::error(const std::string& message) {
    error(message, line, column);
}

void Lexer::error(const std::string& message, int atLine, int atColumn) {
    hadError = true;
    std::cerr << "\nError: " << message << "\n"
              << "  " << (filename.empty() ? "<unknown>" : filename)
              << ":" << atLine << ":" << atColumn << "\n\n";
              
    const std::string* sourceLine = EZ_GetSourceLine(filename, atLine);
    if (sourceLine) {
        std::cerr << "    " << *sourceLine << "\n";
        std::string caret(atColumn > 0 ? atColumn - 1 : 0, ' ');
        std::cerr << "    " << caret << "^\n";
    }
}

void Lexer::scanInterpolatedString() {
    // Backtick template string: `Hello {name}, age {age + 1}`
    // Emits: ( STRING("Hello ") + str(name) + STRING(", age ") + str(age + 1) + STRING("") )
    // We emit a LPAREN, then alternating STRING + PLUS + expression tokens, then RPAREN
    
    int startLine = line;
    int startCol = column;
    
    // Collect all parts first
    struct Part {
        bool isExpr;
        std::string text;
    };
    std::vector<Part> parts;
    std::string currentText;
    
    while (!isAtEnd() && peek() != '`') {
        if (peek() == '\n') {
            currentText += '\n';
            advance();
        } else if (peek() == '\\') {
            advance();
            if (!isAtEnd()) {
                char escaped = advance();
                switch (escaped) {
                    case 'n': currentText += '\n'; break;
                    case 't': currentText += '\t'; break;
                    case 'r': currentText += '\r'; break;
                    case '\\': currentText += '\\'; break;
                    case '`': currentText += '`'; break;
                    case '{': currentText += '{'; break;
                    case '}': currentText += '}'; break;
                    default: currentText += escaped; break;
                }
            } else {
                error("Unterminated template string -- no closing '`' found before end of file", startLine, startCol);
                return;
            }
        } else if (peek() == '{') {
            // Save current text as a string part
            parts.push_back({false, currentText});
            currentText.clear();
            advance(); // consume '{'
            
            // Collect expression text until matching '}'
            std::string exprText;
            int braceDepth = 1;
            while (!isAtEnd() && braceDepth > 0) {
                char p = peek();
                if (p == '"' || p == '\'') {
                    char quote = p;
                    exprText += advance();
                    while (!isAtEnd()) {
                        char inStr = advance();
                        exprText += inStr;
                        if (inStr == '\\' && !isAtEnd()) {
                            exprText += advance(); // skip escaped char
                        } else if (inStr == quote) {
                            break;
                        }
                    }
                    continue;
                }
                if (p == '{') braceDepth++;
                if (p == '}') {
                    braceDepth--;
                    if (braceDepth == 0) break;
                }
                exprText += advance();
            }
            
            if (isAtEnd()) {
                error("Unterminated interpolation in template string -- no closing '}' found before end of file", startLine, startCol);
                return;
            }
            advance(); // consume '}'
            
            if (!exprText.empty()) {
                parts.push_back({true, exprText});
            }
        } else {
            currentText += advance();
        }
    }
    
    if (isAtEnd()) {
        error("Unterminated template string -- no closing '`' found before end of file", startLine, startCol);
        return;
    }
    advance(); // consume closing backtick
    
    // Add trailing text
    parts.push_back({false, currentText});
    
    // If no interpolations, just emit a simple string
    bool hasExpr = false;
    for (auto& p : parts) { if (p.isExpr) { hasExpr = true; break; } }
    
    if (!hasExpr) {
        // Simple string, no interpolation
        std::string fullText;
        for (auto& p : parts) fullText += p.text;
        tokens.push_back(Token(TokenType::STRING, "`" + fullText + "`", fullText, startLine, startCol, filename));
        return;
    }
    
    // Emit: LPAREN + string/expr parts joined by PLUS + RPAREN
    tokens.push_back(Token(TokenType::LPAREN, "(", startLine, startCol, filename));
    
    bool first = true;
    for (auto& part : parts) {
        if (!first) {
            tokens.push_back(Token(TokenType::PLUS, "+", startLine, startCol, filename));
        }
        first = false;
        
        if (!part.isExpr) {
            // String literal part
            tokens.push_back(Token(TokenType::STRING, "\"" + part.text + "\"", part.text, startLine, startCol, filename));
        } else {
            // Expression part: emit str( <tokens> )
            tokens.push_back(Token(TokenType::IDENTIFIER, "str", startLine, startCol, filename));
            tokens.push_back(Token(TokenType::LPAREN, "(", startLine, startCol, filename));
            
            // Sub-lex the expression
            Lexer subLexer(part.text, filename);
            auto subTokens = subLexer.tokenize();
            if (subLexer.hasError()) {
                hadError = true;
                return;
            }
            for (auto& t : subTokens) {
                if (t.type != TokenType::END_OF_FILE && t.type != TokenType::NEWLINE) {
                    t.line = startLine; // Fix line numbers
                    t.filename = filename;
                    tokens.push_back(t);
                }
            }
            
            tokens.push_back(Token(TokenType::RPAREN, ")", startLine, startCol, filename));
        }
    }
    
    tokens.push_back(Token(TokenType::RPAREN, ")", startLine, startCol, filename));
}
