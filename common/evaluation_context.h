#ifndef TOZ3_COMMON_EVALUATION_CONTEXT_H_
#define TOZ3_COMMON_EVALUATION_CONTEXT_H_

#include <z3++.h>

#include <absl/cleanup/cleanup.h>

#include <utility>

#include "ir/node.h"
#include "lib/cstring.h"

namespace P4::ToZ3 {

// Runtime values need evaluation and parser control, independently of the AST visitor used
// to implement them. Evaluation preserves the caller's current scope and traversal context.
class EvaluationContext {
    // The enclosing instance follows the evaluation of apply, including nested
    // calls. Branches and parser paths within the same apply share it.
    struct Instance {
        cstring path;
        cstring type;
    } current_instance;

 protected:
    cstring qualify_name(cstring name) const {
        if (name.startsWith(".")) {
            return name.substr(1);
        }
        if (!current_instance.path) {
            return name;
        }
        // HierarchicalNames qualifies locals with the enclosing type. Replace
        // that prefix with the instance path so that specialization can rename the type.
        const auto prefix = current_instance.type + ".";
        if (name.startsWith(prefix)) {
            name = name.substr(prefix.size());
        }
        return current_instance.path + "." + name;
    }

 public:
    [[nodiscard]] auto enter_instance(cstring path, cstring type) {
        if (!path) {
            // C.apply(...) implicitly constructs C in the caller.
            const auto parent = current_instance.path ? current_instance.path : cstring("$block");
            path = parent + "." + type;
        }
        const auto caller = std::exchange(current_instance, Instance{path, type});
        return absl::Cleanup([this, caller] { current_instance = caller; });
    }

    virtual ~EvaluationContext() = default;
    virtual void evaluate(const IR::Node *node) = 0;
    virtual void reject_parser(const z3::expr &condition, cstring error) = 0;
    virtual void run_parser(cstring start) = 0;
};

}  // namespace P4::ToZ3

#endif  // TOZ3_COMMON_EVALUATION_CONTEXT_H_
