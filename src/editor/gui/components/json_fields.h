#ifndef JSON_FIELDS_H
#define JSON_FIELDS_H

#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace IMComponents {

// A JSON object's values as Inspector rows, for data with no fields of its
// own (Unreal's details of any struct): booleans, numbers, strings, number
// arrays of 2 to 4 as one field, and objects and other arrays folded under
// their key. `skip`: keys left out. True once a value changed
bool JsonFields(nlohmann::ordered_json& object,
                const std::vector<std::string>& skip = {});

}  // namespace IMComponents

#endif  // JSON_FIELDS_H
