#include "molang/MolangInternal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace ysm {
enum class MolangFlow { Normal, Return, Break, Continue };

struct MolangEvaluator {
    std::vector<MolangNode> const& nodes;
    MolangContext& context;
    MolangFlow flow = MolangFlow::Normal;
    std::size_t depth = 0;
    std::optional<MolangValue>* frame = nullptr;
    MolangValue const* frameArguments = nullptr;

#if defined(_MSC_VER)
    __declspec(noinline)
#else
    [[gnu::noinline]]
#endif
    MolangValue evalWithFrame(std::size_t root, MolangValue const* arguments) {
        std::array<std::optional<MolangValue>, MaxIndexedLocals> locals;
        frame = locals.data();
        frameArguments = arguments;
        return eval(root);
    }
    void enterNode() {
        if (context.remainingSteps == 0 || ++depth > 256) throw std::runtime_error("Molang execution budget exceeded");
        --context.remainingSteps;
    }

    MolangValue const* stored(MolangNode const& node) const {
        if (node.domain == SlotDomain::Other) return nullptr;
        if (frame) {
            if (node.domain == SlotDomain::Arguments) return frameArguments;
            if (node.domain == SlotDomain::Temporary) {
                auto const& local = frame[node.localIndex];
                return local ? &*local : nullptr;
            }
        }

        if (node.domain == SlotDomain::Arguments && context.functions.contains(node.text)) return nullptr;
        auto const& slots = node.domain == SlotDomain::Persistent ? context.variables : context.localVariables;
        auto found = slots.find(node.text);
        return found == slots.end() ? nullptr : &found->second;
    }
    double arithmetic(MolangNode const& node) {
        double left = number(node.children[0]);
        double right = number(node.children[1]);
        if (context.legacyMolang) return calculate(node.arithmetic, static_cast<float>(left), static_cast<float>(right));
        return calculate(node.arithmetic, left, right);
    }
    template<class T> static T calculate(Arithmetic op, T left, T right) {
        switch (op) {
        case Arithmetic::Add: return left + right;
        case Arithmetic::Subtract: return left - right;
        case Arithmetic::Multiply: return left * right;
        case Arithmetic::Divide: return right == 0 ? 0 : left / right;
        case Arithmetic::Remainder: return right == 0 ? 0 : std::fmod(left, right);
        default: throw std::logic_error("Invalid arithmetic instruction");
        }
    }
    double number(std::size_t index) {
        auto const& node = nodes[index];
        if (node.kind == MolangKind::Variable) {
            if (auto slot = stored(node)) {
                enterNode();
                --depth;
                if (!slot->isFinite()) throw std::runtime_error("Non-finite Molang result");
                return slot->number();
            }
        } else if (node.kind == MolangKind::Member) {
            if (auto slot = stored(nodes[node.children[0]]); slot && slot->isRecord()) {
                enterNode();
                enterNode();
                depth -= 2;
                return slot->numericField(node.text);
            }
        }
        if (node.kind != MolangKind::Number && node.arithmetic == Arithmetic::None)
            return eval(index).number();
        enterNode();
        double result = node.kind == MolangKind::Number ? node.value : arithmetic(node);
        --depth;
        if (!std::isfinite(result)) throw std::runtime_error("Non-finite Molang result");
        return result;
    }
    MolangValue eval(std::size_t index) {
        enterNode();
        auto result = execute(nodes[index]);
        --depth;
        if (!result.isFinite()) throw std::runtime_error("Non-finite Molang result");
        return result;
    }
    std::string const* legacyVariablePath(MolangNode const& address) const {
        if (!context.legacyMolang || !address.legacySlot) return nullptr;
        auto const& slot = *address.legacySlot;

        if (slot.root != address.children[0] && context.read(nodes[slot.root].text).present()) return nullptr;
        return &slot.name;
    }

    MolangValue execute(MolangNode const& node) {
        switch (node.kind) {
        case MolangKind::Number: return node.value;
        case MolangKind::String: return node.text;
        case MolangKind::Variable: return executeVariable(node);
        case MolangKind::Member: return executeMember(node);
        case MolangKind::Index: return executeIndex(node);
        case MolangKind::Unary: return executeUnary(node);
        case MolangKind::Conditional: return executeConditional(node);
        case MolangKind::ReciprocalExp: return executeReciprocalExp(node);
        case MolangKind::Assign: return executeAssign(node);
        case MolangKind::Binary: return executeBinary(node);
        case MolangKind::Sequence: return executeSequence(node);
        case MolangKind::Return: return executeReturn(node);
        case MolangKind::Break: flow = MolangFlow::Break; return 0.0;
        case MolangKind::Continue: flow = MolangFlow::Continue; return 0.0;
        case MolangKind::Call: return executeCall(node);
        }
        return 0.0;
    }

    MolangValue executeVariable(MolangNode const& node) {
        if (auto value = stored(node)) return *value;
        if (node.text != "math.pi" && !node.text.starts_with("fn.") && !node.text.starts_with("variable.")
            && !node.text.starts_with("temp.") && !node.text.starts_with("context.")) {
            std::optional<MolangCallSignature> dynamic;
            if (auto signature = molangSignatureFor(context, node, dynamic)) {
                if (node.action && !context.allowActions) return {};
                return molangAccepts(context, nodes, node.text, {}, *signature) ? context.call(node.text, {}) : MolangValue{};
            }
        }
        return context.read(node.text);
    }

    MolangValue executeMember(MolangNode const& node) {
        auto child = [&](std::size_t index) { return eval(node.children.at(index)); };
        if (auto receiver = stored(nodes[node.children[0]]); receiver && receiver->present()) {
            enterNode();
            --depth;
            if (!receiver->isFinite()) throw std::runtime_error("Non-finite Molang result");
            if (context.legacyMolang && node.legacySlot && !receiver->isRecord()) return {};
            return receiver->field(node.text);
        }
        auto receiver = child(0);
        if (!receiver.present()) if (auto path = legacyVariablePath(node)) return context.read(*path);
        if (context.legacyMolang && node.legacySlot && !receiver.isRecord()) return {};
        return receiver.field(node.text);
    }

    MolangValue executeIndex(MolangNode const& node) {
        auto child = [&](std::size_t index) { return eval(node.children.at(index)); };

        if (node.argumentIndex != 255) {
            if (auto value = stored(nodes[node.children[0]]); value && value->isArray()) {
                enterNode();
                --depth;
                enterNode();
                --depth;
                auto arguments = value->array();
                return node.argumentIndex < arguments.size() ? arguments[node.argumentIndex] : MolangValue{};
            }
        }
        auto source = child(0);
        double index = child(1).number();
        if (!source.isArray() || index < 0 || index >= source.array().size()) return {};
        return source.array()[static_cast<std::size_t>(index)];
    }

    MolangValue executeUnary(MolangNode const& node) {
        auto child = [&](std::size_t index) { return eval(node.children.at(index)); };
        double n = child(0).number();
        return node.text == "!" ? (n == 0 ? 1.0 : 0.0) : node.text == "-" ? -n : n;
    }

    MolangValue executeConditional(MolangNode const& node) {
        auto child = [&](std::size_t index) { return eval(node.children.at(index)); };
        return child(0).number() != 0 ? child(1) : child(2);
    }

    MolangValue executeReciprocalExp(MolangNode const& node) {
        auto child = [&](std::size_t index) { return eval(node.children.at(index)); };
        auto argument = child(0);
        if (!context.legacyMolang)
            return 1.0 / (1.0 + context.call("math.exp", std::span(&argument, 1)).number());

        return 1.0 / (1.0 + std::exp(argument.number()));
    }

    MolangValue executeAssign(MolangNode const& node) {
        auto child = [&](std::size_t index) { return eval(node.children.at(index)); };
        auto const& address = nodes[node.children[0]];
        bool member = address.kind == MolangKind::Member;
        auto const& base = member ? nodes[address.children[0]] : address;
        bool slot = base.kind == MolangKind::Variable;
        bool temporary = member && !slot;
        if (temporary && base.kind == MolangKind::Index) throw std::runtime_error("Read-only Molang array element");
        if (slot && !base.text.starts_with("variable.") && !base.text.starts_with("temp."))
            throw std::runtime_error("Read-only Molang name: " + base.text);

        bool compound = node.text != "=";
        auto previousSlot = (frame && !member && compound) ? stored(base) : nullptr;
        auto receiver = member ? eval(address.children[0]) : !compound ? MolangValue{} :
            previousSlot ? *previousSlot : context.read(base.text);

        if (member && slot && context.legacyMolang && address.legacySlot && !receiver.isRecord())
            receiver = MolangValue::emptyLegacyStruct();
        auto legacyPath = member && !receiver.present() ? legacyVariablePath(address) : nullptr;
        auto const& target = legacyPath ? *legacyPath : base.text;
        if (legacyPath) {
            if (compound) receiver = context.read(target);
            member = false;
        }
        auto previous = member ? receiver.field(address.text) : receiver;

        auto value = child(1);
        if (compound) {
            double left = previous.number(), right = value.number();
            value = node.text == "+=" ? left + right : node.text == "-=" ? left - right : node.text == "*=" ? left * right : right == 0 ? 0 : left / right;
        }
        if (!value.isFinite()) throw std::runtime_error("Non-finite assignment");
        if (member) {
            auto updated = receiver.withField(address.text, value);
            value = updated.field(address.text);
            if (frame && !temporary && !legacyPath) frame[base.localIndex] = std::move(updated);
            else if (!temporary) context.writeVariable(target, std::move(updated));
        } else {
            if (frame && !legacyPath) frame[base.localIndex] = value;
            else context.writeVariable(target, value);
            if (target.starts_with(roamingPrefix)) value = context.read(target);
        }
        return value;
    }

    MolangValue executeBinary(MolangNode const& node) {
        auto child = [&](std::size_t index) { return eval(node.children.at(index)); };
        if (node.arithmetic != Arithmetic::None) return arithmetic(node);
        auto left = child(0);
        if (node.text == "->") {
            auto const& query = nodes[node.children[1]];
            if (!left.isRecord() || (query.kind != MolangKind::Variable
                && (query.kind != MolangKind::Call || !query.children.empty()))) return {};
            auto owner = left.record();
            if (owner.schema != "projectile_owner") return {};
            auto found = owner.fields.find(query.text);
            return found == owner.fields.end() ? MolangValue{} : found->second;
        }
        if (node.text == "??") return left.present() ? left : child(1);
        if (node.text == "&&") return left.number() != 0 && child(1).number() != 0 ? 1.0 : 0.0;
        if (node.text == "||") return left.number() != 0 || child(1).number() != 0 ? 1.0 : 0.0;
        auto right = child(1);
        double a = left.number(), b = right.number();
        if (node.text == "==") return left == right ? 1.0 : 0.0;
        if (node.text == "!=") return left == right ? 0.0 : 1.0;
        if (node.text == "<") return a < b ? 1.0 : 0.0;
        if (node.text == ">") return a > b ? 1.0 : 0.0;
        if (node.text == "<=") return a <= b ? 1.0 : 0.0;
        return a >= b ? 1.0 : 0.0;
    }

    MolangValue executeSequence(MolangNode const& node) {
        MolangValue result;
        for (auto index : node.children) { result = eval(index); if (flow != MolangFlow::Normal) break; }
        return result;
    }

    MolangValue executeReturn(MolangNode const& node) {
        auto child = [&](std::size_t index) { return eval(node.children.at(index)); };
        auto value = child(0);
        flow = MolangFlow::Return;
        return value;
    }

    MolangValue executeCall(MolangNode const& node) {
        auto child = [&](std::size_t index) { return eval(node.children.at(index)); };
        if (node.text == "loop") {
            if (node.children.size() != 2) throw std::runtime_error("loop requires count and body");
            double count = std::max(0.0, std::floor(child(0).number()));
            if (count > 1024) throw std::runtime_error("Molang loop budget exceeded");
            MolangValue value;
            for (int i = 0; i < static_cast<int>(count); ++i) {
                value = child(1);
                if (flow == MolangFlow::Return) return value;
                bool stop = flow == MolangFlow::Break;
                flow = MolangFlow::Normal;
                if (stop) break;
            }
            return 0.0;
        }

        if (node.action && !context.allowActions) return {};
        if (node.text.starts_with("variable.") || node.text.starts_with("temp.") || node.text.starts_with("context."))
            throw std::runtime_error("Molang variable is not callable: " + node.text);
        std::optional<MolangCallSignature> dynamic;
        auto signature = molangSignatureFor(context, node, dynamic);
        if (!signature || (!node.validBuiltinArguments && !molangAccepts(context, nodes, node.text, node.children, *signature))) return {};

        std::array<MolangValue, 6> localArguments;
        std::vector<MolangValue> largeArguments;
        auto arguments = std::span<MolangValue>(localArguments);
        if (node.children.size() > arguments.size()) {
            largeArguments.resize(node.children.size());
            arguments = largeArguments;
        }
        arguments = arguments.first(node.children.size());
        for (std::size_t i = 0; i < node.children.size(); ++i) {
            arguments[i] = eval(node.children[i]);
            if (signature->stringParameters[i] && !arguments[i].isString()) {
                if (!arguments[i].present() || molangClearLiteral(nodes, node.children[i])) arguments[i] = std::string();
                else return {};
            }
        }
        if (node.math != SourceMath::None) {
            if (auto override = context.functions.find(node.text); override != context.functions.end())
                return override->second(arguments);
            return evaluateSourceMath(node.math, node.text, arguments, context.legacyMolang);
        }
        return context.call(node.text, arguments);
    }
};

MolangValue MolangProgram::invoke(MolangContext& context, std::optional<MolangValue> arguments) const {
    if (context.programDepth >= 128) throw std::runtime_error("Molang function nesting budget exceeded");

    auto readLiteral = [&] {
        if (context.remainingSteps == 0) throw std::runtime_error("Molang execution budget exceeded");
        --context.remainingSteps;
        if (!std::isfinite(literalValue)) throw std::runtime_error("Non-finite Molang result");
        return MolangValue(literalValue);
    };
    if (!impl && !arguments && context.programDepth == 0 && context.localVariables.empty())
        return readLiteral();
    struct Locals {
        MolangContext& context;
        std::optional<MolangContext::Variables> saved;
        explicit Locals(MolangContext& value) : context(value) {
            if (value.programDepth++ > 0) saved.emplace().swap(context.localVariables);
            else if (!context.localVariables.empty()) context.localVariables.clear();
        }
        ~Locals() {
            --context.programDepth;
            if (saved) context.localVariables.swap(*saved);
            else if (!context.localVariables.empty()) context.localVariables.erase("args");
        }
    } locals(context);

    bool indexed = impl && context.programDepth > 1 && impl->indexedFrame && !context.functions.contains("args")
        && std::ranges::none_of(impl->mathCalls, [&](auto const& name) { return context.functions.contains(name); });
    if (arguments && !indexed) context.localVariables["args"] = *arguments;
    if (!impl) return readLiteral();
    MolangEvaluator evaluator{impl->nodes, context};
    auto result = indexed ? evaluator.evalWithFrame(impl->root, arguments ? &*arguments : nullptr) : evaluator.eval(impl->root);
    if (impl->complex && evaluator.flow != MolangFlow::Return) return 0.0;
    return result;
}
}
