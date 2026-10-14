#include "Converter.h"
#include <iostream>

int wmain(int argc, wchar_t** argv)
{
    if (argc == 2 && (std::wstring(argv[1]) == L"--help" || std::wstring(argv[1]) == L"-h"))
    {
        std::cout << "Usage: E999Converter <input.glb> <output.E999>\n"
            "Static or skinned glTF 2.0 binary models with embedded PNG/JPEG textures.\n"
            "Existing output files and texture directories are never overwritten.\n";
        return 0;
    }
    if (argc != 3) { std::cerr << "Usage: E999Converter <input.glb> <output.E999>\n"; return 2; }
    try
    {
        const auto result = e999::ConvertGlb(argv[1], argv[2]);
        for (const auto& warning : result.warnings) std::cout << "Warning: " << warning << '\n';
        std::cout << "Converted: " << result.meshes << " meshes, " << result.materials
            << " materials, " << result.objects << " objects.\n";
        return 0;
    }
    catch (const std::exception& error) { std::cerr << "Conversion failed: " << error.what() << '\n'; return 1; }
}
