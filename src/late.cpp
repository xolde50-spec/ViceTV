#define VH_LATE_IMPL
#include "vh.h"
#define F(n) decltype(&::n) late_##n = nullptr;
VH_LATE(F)
#undef F
const char* lateLoad() {
    HMODULE vh = nullptr;  // le ViceHook auquel Windows nous a reliés, quel que soit son dossier
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)(void*)&scriptRegister, &vh);
    const char* miss = nullptr;
#define F(n) if (!(late_##n = (decltype(late_##n))(void*)GetProcAddress(vh, #n)) && !miss) miss = #n;
    VH_LATE(F)
#undef F
    return miss;
}
