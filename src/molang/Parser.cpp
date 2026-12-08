#include "molang/MolangInternal.h"

#include <algorithm>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace ysm {

void MolangProgram::Impl::compileFrame() {
    std::map<std::string_view, unsigned char> indices;
    std::set<std::string> calls;
    for (auto& node : nodes) {
        if (node.kind == MolangKind::Variable) {
            if (node.domain == SlotDomain::Temporary) {
                auto it = indices.try_emplace(node.text, static_cast<unsigned char>(indices.size())).first;
                if (indices.size() > MaxIndexedLocals) return;
                node.localIndex = it->second;
            } else if (node.domain != SlotDomain::Arguments && node.text != "math.pi") return;
        } else if (node.kind == MolangKind::Call) {
            if (!node.text.starts_with("math.") || !node.builtin) return;
            calls.insert(node.text);
        } else if (node.kind == MolangKind::Member && nodes[node.children[0]].domain != SlotDomain::Temporary) {

            return;
        } else if (node.kind == MolangKind::ReciprocalExp) {

            calls.insert("math.exp");
        }
    }
    if (!indices.empty()) {
        mathCalls.assign(calls.begin(), calls.end());
        indexedFrame = true;
    }
}

class MolangParser : public MolangLexer {
    std::size_t depth = 0;
    MolangDialect dialect;
public:
    std::vector<MolangNode> nodes;
    bool complex = false;
    MolangParser(std::string text, MolangDialect dialect) : MolangLexer(std::move(text)), dialect(dialect) {}
    bool take(char const* symbol) {
        if (kind == TokenKind::Symbol && token == symbol) { next(); return true; }
        return false;
    }
    void require(char const* symbol) { if (!take(symbol)) fail(std::string("Expected ") + symbol); }
    std::size_t add(MolangNode node) {
        if (nodes.size() >= 65536) fail("Node budget exceeded");
        if (node.kind == MolangKind::Variable) {
            if (node.text.starts_with("temp.")) node.domain = SlotDomain::Temporary;
            else if (node.text == "args") node.domain = SlotDomain::Arguments;
            else if (node.text.starts_with("variable.") && !node.text.starts_with(roamingPrefix))
                node.domain = SlotDomain::Persistent;
        }
        if (node.kind == MolangKind::Index && nodes[node.children[0]].domain == SlotDomain::Arguments) {
            auto const& index = nodes[node.children[1]];
            if (index.kind == MolangKind::Number && index.value >= 0 && index.value < 255)
                node.argumentIndex = static_cast<unsigned char>(index.value);
        }
        if (node.kind == MolangKind::Call || (node.kind == MolangKind::Variable &&
            !node.text.starts_with("variable.") && !node.text.starts_with("temp.") && !node.text.starts_with("context.")))
            node.builtin = builtinSignature(node.text);
        if (node.kind == MolangKind::Call || node.kind == MolangKind::Variable)
            node.action = MolangContext::isAction(node.text);

        if (node.kind == MolangKind::Call) node.math = sourceMathOperation(node.text);

        bool plain = node.kind == MolangKind::String || node.kind == MolangKind::Number || node.kind == MolangKind::Variable
            || node.kind == MolangKind::Binary || node.kind == MolangKind::Unary || node.kind == MolangKind::Index;
        if (node.kind == MolangKind::Member) {
            auto const& receiver = nodes[node.children.front()];
            plain = receiver.kind == MolangKind::Variable && receiver.text != "true"
                && receiver.text != "false" && receiver.text != "math.pi";
        }
        if (plain) {
            unsigned char depth = 1;
            for (auto child : node.children) {
                auto prior = nodes[child].plainAccessDepth;
                if (!prior || prior >= 128) { depth = 0; break; }
                depth = std::max(depth, static_cast<unsigned char>(prior + 1));
            }
            node.plainAccessDepth = depth;
        }

        if (node.kind == MolangKind::Call && node.builtin && node.text != "loop"
            && node.children.size() >= node.builtin->minimum && node.children.size() <= node.builtin->maximum) {
            node.validBuiltinArguments = true;
            for (std::size_t i = 0; i < node.children.size(); ++i) {
                auto const& arg = nodes[node.children[i]];
                if (!arg.plainAccessDepth || (node.builtin->stringParameters[i] && arg.kind != MolangKind::String)) {
                    node.validBuiltinArguments = false;
                    break;
                }
            }

            if (node.validBuiltinArguments) node.plainAccessDepth = 1;
        }
        nodes.push_back(std::move(node)); return nodes.size() - 1;
    }
    std::size_t member(std::size_t base, std::string field) {
        auto const& parent = nodes[base];
        MolangNode node{MolangKind::Member, 0, std::move(field), {base}};
        if (parent.legacySlot) {
            node.legacySlot = std::make_unique<LegacyMolangSlot>(
                LegacyMolangSlot{parent.legacySlot->root, parent.legacySlot->name + '.' + node.text});
        } else if (parent.kind == MolangKind::Variable
            && (parent.text.starts_with("variable.") || parent.text.starts_with("temp."))
            && !parent.text.starts_with(roamingPrefix)) {
            node.legacySlot = std::make_unique<LegacyMolangSlot>(LegacyMolangSlot{base, parent.text + '.' + node.text});
        }
        return add(std::move(node));
    }
    std::size_t sequence(bool block) {
        std::vector<std::size_t> statements;
        while (kind != TokenKind::End && !(kind == TokenKind::Symbol && token == "}")) {
            statements.push_back(expression());
            if (!take(";")) break;
            if (!block) complex = true;
        }
        if (block) require("}");
        else if (kind != TokenKind::End) fail("Unexpected token " + token);

        if (!block && statements.size() == 1 && std::none_of(nodes.begin(), nodes.end(), [](auto const& node) {
                return node.kind == MolangKind::Assign || node.kind == MolangKind::Return
                    || node.kind == MolangKind::Break || node.kind == MolangKind::Continue;
            }))
            complex = false;
        return add({MolangKind::Sequence, 0, "", std::move(statements)});
    }
    int precedence() const {
        if (kind != TokenKind::Symbol) return 0;
        if (token == "=" || token == "+=" || token == "-=" || token == "*=" || token == "/=") return 1;
        if (token == "?") return 2;
        if (token == "??") return 3;
        if (token == "||") return 4;
        if (token == "&&") return 5;
        if (token == "==" || token == "!=") return 6;
        if (token == "<" || token == ">" || token == "<=" || token == ">=") return 7;
        if (token == "+" || token == "-") return 8;
        if (token == "*" || token == "/" || token == "%") return 9;
        if (token == "->") return 10;
        return 0;
    }
    std::size_t binary(std::string op, std::size_t left, std::size_t right) {
        auto isOne = [&](std::size_t index) { return nodes[index].kind == MolangKind::Number && nodes[index].value == 1; };
        auto const& sum = nodes[right];
        if (op == "/" && isOne(left) && sum.kind == MolangKind::Binary && sum.text == "+") {
            for (int side = 0; side < 2; ++side) {
                auto const& call = nodes[sum.children[side]];
                if (isOne(sum.children[1 - side]) && call.kind == MolangKind::Call
                    && call.text == "math.exp" && call.children.size() == 1)
                    return add({MolangKind::ReciprocalExp, 0, {}, call.children});
            }
        }
        MolangNode node{MolangKind::Binary, 0, std::move(op), {left, right}};
        if (node.text.size() == 1) switch (node.text.front()) {
        case '+': node.arithmetic = Arithmetic::Add; break;
        case '-': node.arithmetic = Arithmetic::Subtract; break;
        case '*': node.arithmetic = Arithmetic::Multiply; break;
        case '/': node.arithmetic = Arithmetic::Divide; break;
        case '%': node.arithmetic = Arithmetic::Remainder; break;
        }
        return add(std::move(node));
    }
    std::size_t expression(int minimum = 1) {
        if (++depth > 128) fail("Nesting budget exceeded");
        auto left = primary();
        for (int priority; (priority = precedence()) >= minimum && priority > 0;) {
            auto op = token; next();
            if (op == "?") {
                auto yes = expression();
                auto no = add({MolangKind::Number, 0, "", {}});
                if (take(":")) no = expression(priority);
                left = add({MolangKind::Conditional, 0, "", {left, yes, no}});
            } else {
                auto right = expression(priority == 1 ? priority : priority + 1);
                if (priority == 1 && nodes[left].kind != MolangKind::Variable && nodes[left].kind != MolangKind::Member)
                    fail("Assignment needs a writable location");
                left = priority == 1 ? add({MolangKind::Assign, 0, op, {left, right}}) : binary(std::move(op), left, right);
            }
        }
        --depth;
        return left;
    }
    std::size_t primary() {
        auto value = atom();
        while (true) {
            if (take("[")) {
                auto index = expression();
                require("]");
                value = add({MolangKind::Index, 0, "", {value, index}});
            } else if (take(".")) {
                if (kind != TokenKind::Name) fail("Expected member name");
                auto fields = token; next();
                std::size_t offset = 0;
                do {
                    auto end = fields.find('.', offset);
                    auto field = fields.substr(offset, end == std::string::npos ? end : end - offset);
                    if (field.empty()) fail("Empty member name");
                    value = member(value, std::move(field));
                    if (end == std::string::npos) break;
                    offset = end + 1;
                } while (true);
            } else break;
        }
        return value;
    }
    std::size_t atom() {
        if (kind == TokenKind::Number) { double value = numeric; next(); return add({MolangKind::Number, value, "", {}}); }
        if (kind == TokenKind::String) { auto text = token; next(); return add({MolangKind::String, 0, std::move(text), {}}); }
        if (take("(")) { auto result = expression(); require(")"); return result; }
        if (take("{")) return sequence(true);
        if (kind == TokenKind::Symbol && (token == "!" || token == "-" || token == "+")) {
            auto op = token; next(); return add({MolangKind::Unary, 0, op, {expression(10)}});
        }
        if (kind != TokenKind::Name) fail("Expected expression");
        auto name = token; next();
        if (name == "return") {
            bool empty = kind == TokenKind::End || (kind == TokenKind::Symbol && (token == ";" || token == "}"));
            auto value = empty ? add({MolangKind::Number, 0, "", {}}) : expression();
            return add({MolangKind::Return, 0, "", {value}});
        }
        if (name == "break") return add({MolangKind::Break, 0, "", {}});
        if (name == "continue") return add({MolangKind::Continue, 0, "", {}});
        if (name == "nan" || name == "infinity") {
            if (dialect == MolangDialect::Strict) fail("Non-finite literal");
            return add({MolangKind::Number, 0.0, "", {}});
        }
        if (!take("(")) {
            auto first = name.find('.');
            auto end = first == std::string::npos ? first : name.find('.', first + 1);

            if (name.starts_with("variable.roaming.")) end = name.find('.', std::string("variable.roaming.").size());
            auto value = add({MolangKind::Variable, 0, name.substr(0, end), {}});
            while (end != std::string::npos) {
                auto offset = end + 1;
                end = name.find('.', offset);
                auto field = name.substr(offset, end == std::string::npos ? end : end - offset);
                if (field.empty()) fail("Empty member name");
                value = member(value, std::move(field));
            }
            return value;
        }
        std::vector<std::size_t> args;
        if (!take(")")) {
            do { args.push_back(expression()); } while (take(","));
            require(")");
        }
        return add({MolangKind::Call, 0, name, std::move(args)});
    }
};

MolangProgram::MolangProgram(std::string const& source, MolangDialect dialect, bool compileFunctionFrame) {
    if (source.size() > 1024 * 1024) throw std::runtime_error("Molang source budget exceeded");
    MolangParser parser(source, dialect);
    auto root = parser.sequence(false);
    if (!parser.complex && parser.nodes.size() == 1 && parser.nodes.front().kind == MolangKind::Number) {
        literalValue = parser.nodes.front().value;
        return;
    }
    auto program = std::make_shared<Impl>();
    program->nodes = std::move(parser.nodes);
    program->root = root;
    program->complex = parser.complex;
    if (compileFunctionFrame) program->compileFrame();
    impl = std::move(program);
}
}
