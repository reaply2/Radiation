#pragma once
// The part of JSON Schema that our tools use.
#include <nlohmann/json.hpp>

#include <string>

namespace spline::mcp {

using json = nlohmann::json;

// Returns an empty string when the value fits, otherwise what is wrong and
// where. Knows: type, enum, properties, required, additionalProperties, items,
// minItems, maxItems, minLength, maxLength, minimum, maximum.
std::string validate(const json& schema, const json& value, const std::string& where = "");

// Short ways to write schemas.
namespace schema {
json text(const std::string& description);
json choice(const std::string& description, std::initializer_list<const char*> values);
json number(const std::string& description);
json integer(const std::string& description, long long minimum, long long maximum);
json flag(const std::string& description);
json list(const std::string& description, json items, std::size_t max_items = 100000);
json object(json properties, std::initializer_list<const char*> required = {}, const std::string& description = "");
json any_object(const std::string& description); // without fixed properties
json vector(const std::string& description);     // [x, y, z]
} // namespace schema

} // namespace spline::mcp
