#pragma once

#include "Molang.h"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ysm {

class MolangLexer {
public:
    enum class TokenKind { End, Symbol, Number, String, Name };

protected:
    std::string source, token;
    std::size_t cursor = 0;
    TokenKind kind;
    double numeric = 0;

public:
    explicit MolangLexer(std::string text);
    [[noreturn]] void fail(std::string const& message);
    void next();
};

enum class SourceMath : unsigned char { None, Abs, Clamp, Cos, Exp, Floor, Lerp, Max, Min, Mod, Pow, Round, Sin, Sqrt, MinAngle };

enum class MolangKind { Number, String, Variable, Unary, Binary, Assign, Conditional, Call, Index, Member, Sequence, Return, Break, Continue, ReciprocalExp };
enum class Arithmetic { None, Add, Subtract, Multiply, Divide, Remainder };
enum class SlotDomain { Other, Temporary, Persistent, Arguments };
inline constexpr std::size_t MaxIndexedLocals = 32;
struct LegacyMolangSlot {
    std::size_t root;
    std::string name;
};
struct MolangNode {
    MolangKind kind;
    double value = 0;
    std::string text;
    std::vector<std::size_t> children;
    std::unique_ptr<LegacyMolangSlot> legacySlot{};
    MolangCallSignature const* builtin = nullptr;

    unsigned char plainAccessDepth = 0;
    bool validBuiltinArguments = false;
    bool action = false;
    Arithmetic arithmetic = Arithmetic::None;
    SlotDomain domain = SlotDomain::Other;
    unsigned char localIndex = 0;
    unsigned char argumentIndex = 255;
    SourceMath math = SourceMath::None;
};

struct MolangProgram::Impl {
    std::vector<MolangNode> nodes;
    std::size_t root = 0;
    bool complex = false;
    bool indexedFrame = false;
    std::vector<std::string> mathCalls;

    void compileFrame();
};

struct BuiltinInfo {
    MolangCallSignature signature;
    SourceMath math = SourceMath::None;
    bool javaRandom = false;
};
MolangCallSignature const* builtinSignature(std::string const& name);
BuiltinInfo const* builtinInfo(std::string const& name);
SourceMath sourceMathOperation(std::string_view name);
void requireArgumentCount(std::string const& name, std::span<MolangValue const> arguments, std::size_t count);
double argumentNumber(std::span<MolangValue const> arguments, std::size_t index);

MolangValue evaluateSourceMath(SourceMath operation, std::string const& name,
    std::span<MolangValue const> arguments, bool legacyMolang);
bool isBoneVector(std::string_view name);
MolangValue callMathBuiltin(MolangContext& context, std::string const& name, std::span<MolangValue const> arguments);

bool molangAccepts(MolangContext& context, std::vector<MolangNode> const& nodes, std::string const& name,
    std::span<std::size_t const> arguments, MolangCallSignature const& signature);
MolangCallSignature const* molangSignatureFor(MolangContext& context, MolangNode const& node,
    std::optional<MolangCallSignature>& dynamic);
bool molangClearLiteral(std::vector<MolangNode> const& nodes, std::size_t index);

MolangValue eventArguments(std::string const& name, std::span<MolangValue const> arguments);

}
