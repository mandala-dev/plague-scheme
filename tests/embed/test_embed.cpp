#include "runtime/prims.h"
#include "embed/eval.h"
static bool check_results(pscm_vm *vm) {
    pscm_error error = {};
    scm_val values, item;
    if (pscm_eval(vm, "cpp", "(values 5 7)", &values, &error) != PSCM_OK ||
        scm_values_count(values) != 2 || !scm_values_ref(values, 1, &item) || scm_to_fixnum(item) != 7)
        return false;
    return pscm_eval(vm, "cpp", "(error \"example\")", nullptr, &error) == PSCM_ERROR &&
           error.has_condition && scm_error_objectp(error.condition) == SCM_TRUE;
}

int main() {
    pscm_error error = {};
    auto *vm = pscm_vm_create_with_ports(nullptr, nullptr, nullptr, &error);
    if (!vm) return 1;
    bool ok = check_results(vm);
    pscm_vm_destroy(vm);
    return ok ? 0 : 1;
}
