#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace zeta {

class JsonValue {
 public:
  static JsonValue parse(const std::string& text);

  double number() const;
  const std::string& text() const;
  bool boolean() const;
  const std::vector<JsonValue>& items() const;
  const JsonValue& at(std::string_view key) const;

 private:
  enum class Kind { Null, Boolean, Number, Text, Array, Object };
  friend class JsonParser;

  Kind kind_ = Kind::Null;
  bool boolean_ = false;
  double number_ = 0;
  std::string text_;
  std::vector<JsonValue> items_;
  std::vector<std::string> keys_;
};

}
