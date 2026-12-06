#include "interpret/interpreter.h"

namespace beatbox {

namespace {

// Stub: every voice is the fallback drum unless overridden.
class FallbackInterpreter final : public Interpreter {
public:
    explicit FallbackInterpreter(const InterpreterConfig& c) : config(c) {}

    std::vector<Drum> interpret(const Analysis& analysis, const Grid&, const ArrangeSettings& settings, const Profile&,
                                const ContextPrior&) const override {
        std::vector<Drum> drums(analysis.voices.size(), config.fallback);
        for (size_t v = 0; v < drums.size() && v < settings.overrides.size(); ++v)
            if (settings.overrides[v])
                drums[v] = *settings.overrides[v];
        return drums;
    }

private:
    InterpreterConfig config;
};

}

std::unique_ptr<Interpreter> makeInterpreter(const InterpreterConfig& config) {
    return std::make_unique<FallbackInterpreter>(config);
}

std::unique_ptr<Interpreter> makeInterpreter() { return makeInterpreter(InterpreterConfig{}); }

}
