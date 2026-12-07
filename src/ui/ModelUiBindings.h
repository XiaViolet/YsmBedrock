#pragma once

#include "ModelTypes.h"
#include "Molang.h"

namespace ysm {
class ModelUiBindings {
    struct Form {
        std::string type;
        MolangProgram read, write;
        std::vector<MolangProgram> labels;
        double min = 0, max = 100, step = 1;
    };
    std::map<std::string, Form> forms;
    std::set<std::string> formVariables;
public:
    explicit ModelUiBindings(Json const& descriptor = Json::object());

    std::map<std::string,float> snapshotScalars(MolangContext const&) const;
    bool applyScalars(MolangContext&, std::map<std::string,float> const& previous, std::map<std::string,float> const& next) const;
    Json observe(MolangContext const& context) const;
    bool act(MolangContext& context, std::string const& route, double value, int label = -1) const;
    std::set<std::string> roamingFields() const;

    Json describeForms() const;
};
}
