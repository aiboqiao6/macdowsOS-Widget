#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dia2.h>
#include <wrl/client.h>
#include <fstream>
#include <iostream>
#include <string>
using Microsoft::WRL::ComPtr;
static std::string utf8(const wchar_t* text, int count) {
    int size = WideCharToMultiByte(CP_UTF8, 0, text, count, nullptr, 0, nullptr, nullptr);
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text, count, result.data(), size, nullptr, nullptr);
    return result;
}
int wmain(int argc, wchar_t** argv) {
    if (argc != 4) return 2;
    HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(init)) return 3;
    HMODULE module = LoadLibraryExW(argv[1], nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (!module) return 4;
    auto getClass = reinterpret_cast<HRESULT (STDAPICALLTYPE*)(REFCLSID, REFIID, LPVOID*)>(GetProcAddress(module, "DllGetClassObject"));
    ComPtr<IClassFactory> factory;
    ComPtr<IDiaDataSource> source;
    HRESULT hr = getClass ? getClass(CLSID_DiaSource, IID_PPV_ARGS(&factory)) : E_NOINTERFACE;
    if (SUCCEEDED(hr)) hr = factory->CreateInstance(nullptr, __uuidof(IDiaDataSource), reinterpret_cast<void**>(source.GetAddressOf()));
    if (SUCCEEDED(hr)) hr = source->loadDataFromPdb(argv[2]);
    ComPtr<IDiaSession> session;
    if (SUCCEEDED(hr)) hr = source->openSession(&session);
    ComPtr<IDiaSymbol> global;
    if (SUCCEEDED(hr)) hr = session->get_globalScope(&global);
    ComPtr<IDiaEnumSymbols> symbols;
    if (SUCCEEDED(hr)) hr = global->findChildren(SymTagPublicSymbol, nullptr, nsNone, &symbols);
    if (FAILED(hr)) { std::cerr << "DIA HRESULT=0x" << std::hex << hr << '\n'; return 5; }
    std::ofstream output(argv[3], std::ios::binary);
    if (!output) return 6;
    output << "rva\tlength\tname\n";
    unsigned count = 0;
    for (;;) {
        ComPtr<IDiaSymbol> symbol;
        ULONG fetched = 0;
        if (symbols->Next(1, &symbol, &fetched) != S_OK || !fetched) break;
        DWORD rva = 0;
        ULONGLONG length = 0;
        BSTR name = nullptr;
        symbol->get_relativeVirtualAddress(&rva);
        symbol->get_length(&length);
        if (symbol->get_name(&name) == S_OK && name) {
            output << std::hex << rva << '\t' << std::dec << length << '\t' << utf8(name, SysStringLen(name)) << '\n';
            SysFreeString(name);
            ++count;
        }
    }
    std::cout << "symbols=" << count << '\n';
    return 0;
}
