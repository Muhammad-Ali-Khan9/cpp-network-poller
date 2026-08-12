#pragma once

#include <cctype>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace poller {

struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object };

    Type type{Type::Null};
    bool boolean{false};
    double number{0};
    std::string str;
    std::vector<Json> arr;
    std::map<std::string, Json> obj;

    static Json parse(const std::string& text);

    const Json* get(const std::string& key) const {
        if (type != Type::Object) {
            return nullptr;
        }
        const auto it = obj.find(key);
        return it == obj.end() ? nullptr : &it->second;
    }

    std::string asString() const {
        if (type == Type::String) {
            return str;
        }
        if (type == Type::Number) {
            if (number == static_cast<double>(static_cast<long long>(number))) {
                return std::to_string(static_cast<long long>(number));
            }
            return std::to_string(number);
        }
        if (type == Type::Bool) {
            return boolean ? "true" : "false";
        }
        return {};
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& text) : text_(text) {}

    Json parseValue() {
        skip();
        if (pos_ >= text_.size()) {
            throw std::runtime_error("unexpected end of JSON");
        }
        const char c = text_[pos_];
        if (c == '{') {
            return parseObject();
        }
        if (c == '[') {
            return parseArray();
        }
        if (c == '"') {
            Json value;
            value.type = Json::Type::String;
            value.str = parseString();
            return value;
        }
        if (c == 't' || c == 'f') {
            return parseBool();
        }
        if (c == 'n') {
            return parseNull();
        }
        if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
            return parseNumber();
        }
        throw std::runtime_error(std::string("unexpected JSON character: ") + c);
    }

    void finish() {
        skip();
        if (pos_ < text_.size()) {
            throw std::runtime_error("trailing JSON data");
        }
    }

private:
    void skip() {
        while (pos_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[pos_]))) {
            ++pos_;
        }
    }

    char peek() {
        skip();
        if (pos_ >= text_.size()) {
            throw std::runtime_error("unexpected end of JSON");
        }
        return text_[pos_];
    }

    char next() {
        const char c = peek();
        ++pos_;
        return c;
    }

    void expect(char c) {
        if (next() != c) {
            throw std::runtime_error(std::string("expected '") + c + "' in JSON");
        }
    }

    Json parseObject() {
        expect('{');
        Json value;
        value.type = Json::Type::Object;
        skip();
        if (peek() == '}') {
            ++pos_;
            return value;
        }
        while (true) {
            if (peek() != '"') {
                throw std::runtime_error("expected JSON object key");
            }
            const std::string key = parseString();
            expect(':');
            value.obj[key] = parseValue();
            skip();
            const char c = next();
            if (c == '}') {
                break;
            }
            if (c != ',') {
                throw std::runtime_error("expected ',' or '}' in JSON object");
            }
        }
        return value;
    }

    Json parseArray() {
        expect('[');
        Json value;
        value.type = Json::Type::Array;
        skip();
        if (peek() == ']') {
            ++pos_;
            return value;
        }
        while (true) {
            value.arr.push_back(parseValue());
            skip();
            const char c = next();
            if (c == ']') {
                break;
            }
            if (c != ',') {
                throw std::runtime_error("expected ',' or ']' in JSON array");
            }
        }
        return value;
    }

    std::string parseString() {
        expect('"');
        std::string out;
        while (pos_ < text_.size()) {
            const char c = text_[pos_++];
            if (c == '"') {
                return out;
            }
            if (c != '\\') {
                out += c;
                continue;
            }
            if (pos_ >= text_.size()) {
                throw std::runtime_error("unterminated JSON escape");
            }
            const char e = text_[pos_++];
            switch (e) {
                case '"':
                case '\\':
                case '/':
                    out += e;
                    break;
                case 'b':
                    out += '\b';
                    break;
                case 'f':
                    out += '\f';
                    break;
                case 'n':
                    out += '\n';
                    break;
                case 'r':
                    out += '\r';
                    break;
                case 't':
                    out += '\t';
                    break;
                default:
                    out += e;
                    break;
            }
        }
        throw std::runtime_error("unterminated JSON string");
    }

    Json parseNumber() {
        const std::size_t start = pos_;
        if (text_[pos_] == '-') {
            ++pos_;
        }
        while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
            ++pos_;
        }
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            while (pos_ < text_.size() && std::isdigit(static_cast<unsigned char>(text_[pos_]))) {
                ++pos_;
            }
        }
        Json value;
        value.type = Json::Type::Number;
        value.number = std::stod(text_.substr(start, pos_ - start));
        return value;
    }

    Json parseBool() {
        Json value;
        value.type = Json::Type::Bool;
        if (text_.compare(pos_, 4, "true") == 0) {
            pos_ += 4;
            value.boolean = true;
            return value;
        }
        if (text_.compare(pos_, 5, "false") == 0) {
            pos_ += 5;
            value.boolean = false;
            return value;
        }
        throw std::runtime_error("invalid JSON boolean");
    }

    Json parseNull() {
        if (text_.compare(pos_, 4, "null") != 0) {
            throw std::runtime_error("invalid JSON null");
        }
        pos_ += 4;
        return {};
    }

    const std::string& text_;
    std::size_t pos_{0};
};

inline Json Json::parse(const std::string& text) {
    JsonParser parser(text);
    Json value = parser.parseValue();
    parser.finish();
    return value;
}

}  // namespace poller
