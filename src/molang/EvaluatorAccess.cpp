#include "molang/MolangInternal.h"

#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace ysm {
namespace {

void validateAccess(MolangContext& context, std::vector<MolangNode> const& nodes, std::size_t index,
    std::size_t nesting = 0);

enum class Shape { Unknown, Scalar, String, Record, Missing };
bool clearLiteral(std::vector<MolangNode> const& nodes, std::size_t index) {
    auto const& node = nodes[index];
    return (node.kind == MolangKind::Number && node.value == 0)
        || (node.kind == MolangKind::Variable && node.text == "false");
}
Shape shape(std::vector<MolangNode> const& nodes, std::size_t index, std::size_t nesting = 0) {
    if (nesting >= 128) return Shape::Unknown;
    auto const& node = nodes[index];
    auto child = [&](std::size_t i) { return shape(nodes, node.children[i], nesting + 1); };
    switch (node.kind) {
    case MolangKind::Number: case MolangKind::Unary: return Shape::Scalar;
    case MolangKind::String: return Shape::String;
    case MolangKind::Variable:
        if (node.text == "null") return Shape::Missing;
        if (node.text == "true" || node.text == "false" || node.text == "math.pi") return Shape::Scalar;
        return Shape::Unknown;
    case MolangKind::Binary:
        if (node.text != "??") return Shape::Scalar;
        return child(0) == child(1) ? child(0) : Shape::Unknown;
    case MolangKind::Assign: return node.text == "=" ? child(1) : Shape::Scalar;
    case MolangKind::Conditional: return child(1) == child(2) ? child(1) : Shape::Unknown;
    case MolangKind::Return: return child(0);
    case MolangKind::Call:
        if (node.text.starts_with("math.") || node.text == "ysm.keyboard" || node.text == "ysm.first_order"
            || node.text == "ysm.second_order") return Shape::Scalar;
        if (isBoneVector(node.text)) return Shape::Record;
        if (node.text == "ysm.mod_version" || node.text == "ysm.shoot_item_id" || node.text == "ysm.relative_block_name")
            return Shape::String;
        return Shape::Unknown;
    default: return Shape::Unknown;
    }
}
MolangCallSignature const* signatureFor(MolangContext& context, MolangNode const& node, std::optional<MolangCallSignature>& dynamic) {
    if (node.builtin) return node.builtin;
    dynamic = context.signature(node.text);
    return dynamic ? &*dynamic : nullptr;
}
bool accepts(MolangContext& context, std::vector<MolangNode> const& nodes, std::string const& name, std::span<std::size_t const> arguments, MolangCallSignature const& signature) {
    if (arguments.size() < signature.minimum || arguments.size() > signature.maximum) {
        context.diagnose("Recovered Molang argument count: " + name + " (" + std::to_string(signature.minimum)
            + ".." + std::to_string(signature.maximum) + ")");
        return false;
    }
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        validateAccess(context, nodes, arguments[i]);
        if (!signature.stringParameters[i]) continue;
        auto type = shape(nodes, arguments[i]);
        if ((type == Shape::Scalar && !clearLiteral(nodes, arguments[i])) || type == Shape::Record) {
            return false;
        }
    }
    return true;
}
void validateAccess(MolangContext& context, std::vector<MolangNode> const& nodes, std::size_t index, std::size_t nesting) {
    if (nesting >= 128) throw std::runtime_error("Molang access analysis budget exceeded");
    auto const& node = nodes[index];
    if (node.plainAccessDepth && nesting + node.plainAccessDepth <= 128) return;
    if (node.kind == MolangKind::Call && node.text != "loop") {
        std::optional<MolangCallSignature> dynamic;
        if (auto signature = signatureFor(context, node, dynamic)) accepts(context, nodes, node.text, node.children, *signature);
        return;
    }
    if (node.kind == MolangKind::Assign) {
        auto const& address = nodes[node.children[0]];
        auto const& base = address.kind == MolangKind::Member ? nodes[address.children[0]] : address;
        if (base.kind == MolangKind::Variable && !base.text.starts_with("variable.") && !base.text.starts_with("temp."))
            throw std::runtime_error("Read-only Molang name: " + base.text);
        if (address.kind == MolangKind::Member && base.kind == MolangKind::Index)
            throw std::runtime_error("Read-only Molang array element");
    }
    if (node.kind == MolangKind::Member) {
        auto receiver = shape(nodes, node.children[0]);
        if (receiver == Shape::Scalar || receiver == Shape::String)
            throw std::runtime_error("Molang member receiver is not a record");
        auto const& base = nodes[node.children[0]];
        if (base.kind == MolangKind::Call && isBoneVector(base.text)
            && node.text != "x" && node.text != "y" && node.text != "z")
            throw std::runtime_error("Unknown Molang record field: " + node.text);
    }
    for (auto child : node.children) validateAccess(context, nodes, child, nesting + 1);
}
}

bool molangAccepts(MolangContext& context, std::vector<MolangNode> const& nodes, std::string const& name,
    std::span<std::size_t const> arguments, MolangCallSignature const& signature) {
    return accepts(context, nodes, name, arguments, signature);
}
MolangCallSignature const* molangSignatureFor(MolangContext& context, MolangNode const& node,
    std::optional<MolangCallSignature>& dynamic) {
    return signatureFor(context, node, dynamic);
}
bool molangClearLiteral(std::vector<MolangNode> const& nodes, std::size_t index) {
    return clearLiteral(nodes, index);
}
}
