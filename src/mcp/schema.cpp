#include "mcp/schema.h"

#include <algorithm>
#include <cmath>

namespace spline::mcp {
namespace {

bool has_type(const std::string& type, const json& value) {
    if (type == "object") return value.is_object();
    if (type == "array") return value.is_array();
    if (type == "string") return value.is_string();
    if (type == "boolean") return value.is_boolean();
    if (type == "null") return value.is_null();
    if (type == "number") return value.is_number();
    if (type == "integer") {
        return value.is_number_integer() || (value.is_number_float() && std::trunc(value.get<double>()) == value.get<double>());
    }
    return false;
}

// JSON Schema counts characters, not bytes.
std::size_t characters(const std::string& text) {
    return static_cast<std::size_t>(std::count_if(text.begin(), text.end(), [](char c) { return (c & 0xC0) != 0x80; }));
}

} // namespace

std::string validate(const json& schema, const json& value, const std::string& where) {
    const std::string at = where.empty() ? "the value" : "\"" + where + "\"";
    if (const auto it = schema.find("type"); it != schema.end()) {
        bool fits = false;
        std::string names;
        for (const json& type : it->is_array() ? *it : json::array({*it})) {
            fits = fits || has_type(type.get_ref<const std::string&>(), value);
            names += (names.empty() ? "" : " or ") + type.get<std::string>();
        }
        if (!fits) return at + " must be of type " + names + ".";
    }
    if (const auto it = schema.find("enum"); it != schema.end() && std::find(it->begin(), it->end(), value) == it->end()) {
        std::string names;
        for (const json& option : *it) names += (names.empty() ? "" : ", ") + option.dump();
        return at + " must be one of " + names + ".";
    }
    if (value.is_number()) {
        const double number = value.get<double>();
        if (const auto it = schema.find("minimum"); it != schema.end() && number < it->get<double>()) return at + " must be at least " + it->dump() + ".";
        if (const auto it = schema.find("maximum"); it != schema.end() && number > it->get<double>()) return at + " must be at most " + it->dump() + ".";
    }
    if (value.is_string()) {
        const std::size_t length = characters(value.get_ref<const std::string&>());
        if (length < schema.value("minLength", std::size_t{0})) return at + " is too short.";
        if (length > schema.value("maxLength", SIZE_MAX)) return at + " is too long.";
    }
    if (value.is_array()) {
        if (value.size() < schema.value("minItems", std::size_t{0})) return at + " needs at least " + schema["minItems"].dump() + " items.";
        if (value.size() > schema.value("maxItems", SIZE_MAX)) return at + " allows at most " + schema["maxItems"].dump() + " items.";
        if (const auto it = schema.find("items"); it != schema.end()) {
            for (std::size_t i = 0; i < value.size(); ++i) {
                if (std::string e = validate(*it, value[i], where + "[" + std::to_string(i) + "]"); !e.empty()) return e;
            }
        }
    }
    if (value.is_object()) {
        const std::string prefix = where.empty() ? "" : where + ".";
        if (const auto it = schema.find("required"); it != schema.end()) {
            for (const json& name : *it) {
                if (!value.contains(name.get_ref<const std::string&>())) return "\"" + prefix + name.get<std::string>() + "\" is missing.";
            }
        }
        const auto properties = schema.find("properties");
        for (const auto& [name, child] : value.items()) {
            if (properties != schema.end() && properties->contains(name)) {
                if (std::string e = validate((*properties)[name], child, prefix + name); !e.empty()) return e;
            } else if (const auto it = schema.find("additionalProperties"); it != schema.end()) {
                if (it->is_boolean()) {
                    if (!it->get<bool>()) return "\"" + prefix + name + "\" is not a known property.";
                } else if (std::string e = validate(*it, child, prefix + name); !e.empty()) {
                    return e;
                }
            }
        }
    }
    return {};
}

namespace schema {

json text(const std::string& description) { return {{"type", "string"}, {"description", description}}; }
json choice(const std::string& description, std::initializer_list<const char*> values) {
    json out = text(description);
    out["enum"] = json::array();
    for (const char* value : values) out["enum"].push_back(value);
    return out;
}
json number(const std::string& description) { return {{"type", "number"}, {"description", description}}; }
json integer(const std::string& description, long long minimum, long long maximum) {
    return {{"type", "integer"}, {"description", description}, {"minimum", minimum}, {"maximum", maximum}};
}
json flag(const std::string& description) { return {{"type", "boolean"}, {"description", description}}; }
json list(const std::string& description, json items, std::size_t max_items) {
    return {{"type", "array"}, {"description", description}, {"items", std::move(items)}, {"maxItems", max_items}};
}
json object(json properties, std::initializer_list<const char*> required, const std::string& description) {
    json out{{"type", "object"}, {"properties", properties.is_null() ? json::object() : std::move(properties)}, {"additionalProperties", false}};
    if (required.size() > 0) {
        out["required"] = json::array();
        for (const char* name : required) out["required"].push_back(name);
    }
    if (!description.empty()) out["description"] = description;
    return out;
}
json any_object(const std::string& description) { return {{"type", "object"}, {"description", description}}; }
json vector(const std::string& description) {
    return {{"type", "array"}, {"description", description}, {"items", {{"type", "number"}}}, {"minItems", 3}, {"maxItems", 3}};
}

} // namespace schema
} // namespace spline::mcp
