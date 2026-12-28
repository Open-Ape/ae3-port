// Build tool: compiles the shaders into a header, so that the library needs neither files nor a compiler when it runs.
// It uses the compiler library that is part of Windows and of its SDK.   compile <folder of the shaders> <header>
#include <d3dcompiler.h>
#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <string>

namespace {

void compile(std::FILE* header, const std::filesystem::path& file, const char* entry, const char* model,
             const D3D_SHADER_MACRO* macros, const std::string& name) {
    ID3DBlob *code = nullptr, *errors = nullptr;
    const auto result = D3DCompileFromFile(file.c_str(), macros, D3D_COMPILE_STANDARD_FILE_INCLUDE, entry, model,
                                           D3DCOMPILE_OPTIMIZATION_LEVEL3 | D3DCOMPILE_ENABLE_STRICTNESS |
                                               D3DCOMPILE_WARNINGS_ARE_ERRORS,
                                           0, &code, &errors);
    if (errors) std::fprintf(stderr, "%s", static_cast<const char*>(errors->GetBufferPointer()));
    if (FAILED(result)) throw result;
    std::fprintf(header, "inline constexpr unsigned char %s[] = {", name.c_str());
    const auto* bytes = static_cast<const unsigned char*>(code->GetBufferPointer());
    for (SIZE_T i = 0; i < code->GetBufferSize(); ++i) std::fprintf(header, "%s%u,", i % 32 ? "" : "\n", bytes[i]);
    std::fprintf(header, "\n};\n");
    code->Release();
    if (errors) errors->Release();
}

} // namespace

// Wide letters: the repository may lie in a folder with a name in any language.
int wmain(int count, wchar_t** arguments) {
    if (count != 3) return 2;
    const std::filesystem::path folder = arguments[1];
    std::FILE* header = nullptr;
    if (_wfopen_s(&header, arguments[2], L"w")) return 2;
    try {
        std::fprintf(header, "// Made by shaders/compile.cpp.\n#pragma once\n\nnamespace renderer::d3d11::shaders {\n");
        compile(header, folder / "draw_vertex.hlsl", "main", "vs_5_0", nullptr, "draw_vertex");
        for (const char* textured : {"0", "1", "2", "3", "4"})
            for (const char* target : {"0", "1", "2"})
                for (const char* tested : {"0", "1"})
                    for (const char* factor : {"0", "1"}) {
                        const D3D_SHADER_MACRO macros[]{{"TEXTURED", textured}, {"TARGET", target}, {"TESTED", tested}, {"FACTOR", factor}, {}};
                        compile(header, folder / "draw_pixel.hlsl", "main", "ps_5_0", macros,
                                std::string("draw_pixel_") + textured + target + tested + factor);
                    }
        std::fprintf(header, "inline constexpr struct { const unsigned char* code; unsigned size; } draw_pixel[5][3][2][2] = {");
        for (int i = 0; i < 60; ++i) {
            const auto name = "draw_pixel_" + std::to_string(i / 12) + std::to_string(i / 4 % 3) + std::to_string(i / 2 % 2) + std::to_string(i % 2);
            std::fprintf(header, "%s%s%s{%s, sizeof %s}%s%s%s,", i % 12 ? "" : "{", i % 4 ? "" : "{", i % 2 ? "" : "{", name.c_str(),
                         name.c_str(), i % 2 ? "}" : "", i % 4 == 3 ? "}" : "", i % 12 == 11 ? "}" : "");
        }
        std::fprintf(header, "};\n");
        const D3D_SHADER_MACRO slanted[]{{"TEXTURED", "4"}, {"TARGET", "0"}, {"TESTED", "0"}, {"FACTOR", "0"}, {"SLANTED", "1"}, {}};
        compile(header, folder / "draw_pixel.hlsl", "main", "ps_5_0", slanted, "slanted");
        // Pictures of mods: the first three rows are for TEXTURED 3 with each TARGET, the last is for 4, which has only the first
        std::string table = "inline constexpr struct { const unsigned char* code; unsigned size; } draw_replaced[4][2][2] = {";
        for (int i = 0; i < 16; ++i) {
            const std::string textured = i < 12 ? "3" : "4", target = std::to_string(i / 4 % 3), tested = std::to_string(i / 2 % 2), factor = std::to_string(i % 2);
            const D3D_SHADER_MACRO macros[]{{"REPLACED", "1"},         {"TEXTURED", textured.c_str()}, {"TARGET", target.c_str()}, {"TESTED", tested.c_str()},
                                            {"FACTOR", factor.c_str()}, {}};
            const auto name = "draw_replaced_" + textured + target + tested + factor;
            compile(header, folder / "draw_pixel.hlsl", "main", "ps_5_0", macros, name);
            table += (i % 4 ? "" : "{") + std::string(i % 2 ? "" : "{") + "{" + name + ", sizeof " + name + "}" + (i % 2 ? "}" : "") + (i % 4 == 3 ? "}," : ",");
        }
        std::fprintf(header, "%s};\n", table.c_str());
        const D3D_SHADER_MACRO slanted_replaced[]{{"REPLACED", "1"}, {"TEXTURED", "4"}, {"TARGET", "0"}, {"TESTED", "0"}, {"FACTOR", "0"}, {"SLANTED", "1"}, {}};
        compile(header, folder / "draw_pixel.hlsl", "main", "ps_5_0", slanted_replaced, "slanted_replaced");
        compile(header, folder / "copy.hlsl", "vertex", "vs_5_0", nullptr, "copy_vertex");
        for (const char* entry : {"load_colour", "load_depth", "store_colour", "store_depth", "show", "show_field", "to_alpha", "enlarge"})
            compile(header, folder / "copy.hlsl", entry, "ps_5_0", nullptr, entry);
        compile(header, folder / "look.hlsl", "look", "ps_5_0", nullptr, "look");
        std::fprintf(header, "}\n");
    } catch (HRESULT) {
        std::fclose(header);
        _wremove(arguments[2]);
        return 1;
    }
    std::fclose(header);
}
