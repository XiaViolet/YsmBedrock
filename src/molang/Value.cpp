#include "molang/MolangInternal.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <variant>

namespace ysm {

double MolangValue::number() const {
    if (auto number = std::get_if<double>(&value)) return *number;
    if (auto text = std::get_if<std::string>(&value)) return text->empty() ? 0 : 1;
    if (isArray()) return array().empty() ? 0 : 1;
    if (isRecord()) return 1;
    return 0;
}
MolangValue::MolangValue(std::string schema, std::map<std::string, MolangValue> fields) {
    if (schema.empty() || fields.size() > 256) throw std::runtime_error("Invalid Molang record schema");
    for (auto const& [name, field] : fields) {
        if (name.empty() || field.isArray() || field.isRecord()) throw std::runtime_error("Molang records must be flat");
        if (!field.isString() && !std::isfinite(field.number())) throw std::runtime_error("Non-finite Molang record field");
    }
    value = std::make_shared<MolangRecord const>(MolangRecord{std::move(schema), std::move(fields)});
}
MolangValue MolangValue::vector(std::array<double, 3> const& values) {
    Vector coordinates{static_cast<float>(values[0]), static_cast<float>(values[1]), static_cast<float>(values[2])};
    for (float coordinate : coordinates)
        if (!std::isfinite(coordinate)) throw std::runtime_error("Non-finite Molang record field");
    MolangValue result;
    result.value = coordinates;
    return result;
}
static int coordinateIndex(std::string const& name) {
    if (name.size() != 1) return -1;
    char axis = name.front();
    if (axis >= 'x' && axis <= 'z') return axis - 'x';
    return axis == 'w' ? 3 : -1;
}
MolangRecord MolangValue::record() const {
    if (auto coords = std::get_if<Coordinates>(&value)) {
        MolangRecord result{"ysm.legacy_struct", {}, true};
        constexpr char const* names[]{"x", "y", "z", "w"};
        for (int i = 0; i < 4; ++i)
            if (coords->defined & (1u << i)) result.fields.emplace(names[i], static_cast<double>(coords->axes[i]));
        return result;
    }
    if (auto coordinates = std::get_if<Vector>(&value)) return {"ysm.vector", {
        {"x", static_cast<double>((*coordinates)[0])}, {"y", static_cast<double>((*coordinates)[1])},
        {"z", static_cast<double>((*coordinates)[2])}}};
    if (auto entry = std::get_if<std::shared_ptr<MolangRecord const>>(&value)) return **entry;
    throw std::runtime_error("Molang member receiver is not a record");
}
MolangValue MolangValue::field(std::string const& name) const {
    if (!present()) return {};
    if (auto coords = std::get_if<Coordinates>(&value)) {
        int index = coordinateIndex(name);
        if (index < 0 || !(coords->defined & (1u << index))) return {};
        return static_cast<double>(coords->axes[index]);
    }
    if (auto coordinates = std::get_if<Vector>(&value)) {
        if (name.size() == 1 && name[0] >= 'x' && name[0] <= 'z')
            return static_cast<double>((*coordinates)[name[0] - 'x']);
        throw std::runtime_error("Unknown Molang record field: " + name);
    }
    auto entry = std::get_if<std::shared_ptr<MolangRecord const>>(&value);
    if (!entry) throw std::runtime_error("Molang member receiver is not a record");
    auto const& fields = (*entry)->fields;
    auto found = fields.find(name);
    if (found == fields.end()) {
        if ((*entry)->extensible) return {};
        throw std::runtime_error("Unknown Molang record field: " + name);
    }
    return found->second;
}
double MolangValue::numericField(std::string const& name) const {

    int axis = coordinateIndex(name);
    if (auto coords = std::get_if<Coordinates>(&value)) {
        return axis >= 0 && (coords->defined & (1u << axis)) ? coords->axes[axis] : 0;
    }
    if (auto vec = std::get_if<Vector>(&value); vec && axis >= 0 && axis < 3) return (*vec)[axis];
    auto result = field(name);
    if (!result.isFinite()) throw std::runtime_error("Non-finite Molang result");
    return result.number();
}
MolangValue MolangValue::withField(std::string const& name, MolangValue const& next) const {
    if (!present()) throw std::runtime_error("Cannot write a missing Molang record");
    if (auto coordinates = std::get_if<Vector>(&value)) {
        if (name.size() != 1 || name[0] < 'x' || name[0] > 'z') throw std::runtime_error("Unknown Molang record field: " + name);
        if (next.isArray() || next.isRecord()) throw std::runtime_error("Incompatible Molang record field: " + name);
        float scalar = static_cast<float>(next.number());
        if (!std::isfinite(scalar)) throw std::runtime_error("Non-finite Molang record field");
        MolangValue result = *this;
        std::get<Vector>(result.value)[name[0] - 'x'] = scalar;
        return result;
    }
    if (auto coords = std::get_if<Coordinates>(&value)) {
        int index = coordinateIndex(name);
        if (auto number = std::get_if<double>(&next.value); number && index >= 0) {
            float scalar = static_cast<float>(*number);
            if (!std::isfinite(scalar)) throw std::runtime_error("Non-finite Molang record field");
            auto updated = *coords;
            updated.defined |= static_cast<unsigned char>(1u << index);
            updated.axes[index] = scalar;
            MolangValue result;
            result.value = updated;
            return result;
        }
    }
    auto [schema, fields, extensible] = record();
    if (extensible) {
        if (fields.size() >= 256 && !fields.contains(name)) throw std::runtime_error("Molang record field limit exceeded");
        fields[name] = next;
        MolangValue result;
        result.value = std::make_shared<MolangRecord const>(MolangRecord{std::move(schema), std::move(fields), true});
        return result;
    }
    auto found = fields.find(name);
    if (found == fields.end()) throw std::runtime_error("Unknown Molang record field: " + name);
    if (next.isArray() || next.isRecord() || (found->second.isString() && next.present() && !next.isString()))
        throw std::runtime_error("Incompatible Molang record field: " + name);
    found->second = found->second.isString() ? (next.present() ? next : MolangValue(std::string()))
        : MolangValue(static_cast<double>(static_cast<float>(next.number())));
    return MolangValue(std::move(schema), std::move(fields));
}
std::span<MolangValue const> MolangValue::array() const {
    if (auto values = std::get_if<std::shared_ptr<std::vector<MolangValue> const>>(&value)) return **values;
    return {};
}
std::string MolangValue::string() const {
    if (auto text = std::get_if<std::string>(&value)) return *text;
    return std::to_string(number());
}
bool MolangValue::operator==(MolangValue const& other) const {
    if (isString() && other.isString()) return stringValue() == other.stringValue();
    if (isArray() && other.isArray()) return std::equal(array().begin(), array().end(), other.array().begin(), other.array().end());
    if (isRecord() && other.isRecord()) {
        if (auto coordinates = std::get_if<Vector>(&value))
            if (auto rhs = std::get_if<Vector>(&other.value)) return *coordinates == *rhs;
        auto left = record(), right = other.record();
        return left.schema == right.schema && left.fields == right.fields;
    }
    if ((isRecord() || isArray() || isString()) && (other.isRecord() || other.isArray() || other.isString())) return false;
    return number() == other.number();
}
}
