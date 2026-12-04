#include "json.h"

#include <cstdlib>
#include <stdexcept>

namespace zeta {

class JsonParser {
 public:
  explicit JsonParser(const std::string& text) : text_(text) {}

  JsonValue document() {
    JsonValue result = value();
    skip_space();
    if (at_ != text_.size()) fail("unexpected text after the value");
    return result;
  }

 private:
  [[noreturn]] void fail(const std::string& message) const {
    throw std::runtime_error("json: " + message + " at byte " + std::to_string(at_));
  }

  void skip_space() {
    while (at_ < text_.size() && (text_[at_] == ' ' || text_[at_] == '\n' || text_[at_] == '\r' || text_[at_] == '\t'))
      ++at_;
  }

  bool take(char expected) {
    skip_space();
    if (at_ < text_.size() && text_[at_] == expected) {
      ++at_;
      return true;
    }
    return false;
  }

  void expect(char expected) {
    if (!take(expected)) fail(std::string("expected '") + expected + "'");
  }

  bool take_word(std::string_view word) {
    if (text_.compare(at_, word.size(), word) != 0) return false;
    at_ += word.size();
    return true;
  }

  std::string quoted() {
    expect('"');
    const std::size_t end = text_.find_first_of("\"\\", at_);
    if (end == std::string::npos) fail("unterminated string");
    if (text_[end] == '\\') fail("escapes in strings are not supported");
    std::string result = text_.substr(at_, end - at_);
    at_ = end + 1;
    return result;
  }

  JsonValue value() {
    skip_space();
    if (at_ >= text_.size()) fail("unexpected end");
    JsonValue result;
    const char first = text_[at_];
    if (first == '{') {
      result.kind_ = JsonValue::Kind::Object;
      ++at_;
      if (take('}')) return result;
      do {
        result.keys_.push_back(quoted());
        expect(':');
        result.items_.push_back(value());
      } while (take(','));
      expect('}');
    } else if (first == '[') {
      result.kind_ = JsonValue::Kind::Array;
      ++at_;
      if (take(']')) return result;
      do result.items_.push_back(value());
      while (take(','));
      expect(']');
    } else if (first == '"') {
      result.kind_ = JsonValue::Kind::Text;
      result.text_ = quoted();
    } else if (take_word("true") || take_word("false")) {
      result.kind_ = JsonValue::Kind::Boolean;
      result.boolean_ = first == 't';
    } else if (take_word("null")) {
      result.kind_ = JsonValue::Kind::Null;
    } else {
      const char* begin = text_.c_str() + at_;
      char* end = nullptr;
      result.kind_ = JsonValue::Kind::Number;
      result.number_ = std::strtod(begin, &end);
      if (end == begin) fail("expected a value");
      at_ += static_cast<std::size_t>(end - begin);
    }
    return result;
  }

  const std::string& text_;
  std::size_t at_ = 0;
};

JsonValue JsonValue::parse(const std::string& text) { return JsonParser(text).document(); }

double JsonValue::number() const {
  if (kind_ != Kind::Number) throw std::runtime_error("json: expected a number");
  return number_;
}

const std::string& JsonValue::text() const {
  if (kind_ != Kind::Text) throw std::runtime_error("json: expected a string");
  return text_;
}

bool JsonValue::boolean() const {
  if (kind_ != Kind::Boolean) throw std::runtime_error("json: expected true or false");
  return boolean_;
}

const std::vector<JsonValue>& JsonValue::items() const {
  if (kind_ != Kind::Array) throw std::runtime_error("json: expected an array");
  return items_;
}

const JsonValue& JsonValue::at(std::string_view key) const {
  if (kind_ != Kind::Object) throw std::runtime_error("json: expected an object");
  for (std::size_t i = 0; i < keys_.size(); ++i)
    if (keys_[i] == key) return items_[i];
  throw std::runtime_error("json: no key \"" + std::string(key) + "\"");
}

}
