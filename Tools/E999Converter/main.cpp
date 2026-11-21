#include "Converter.h"
#include <iostream>
#include <string>

int wmain(int argc, wchar_t** argv)
{
    const char* usage = "Usage: E999Converter <input.glb> <output.E999> [--displace <metres>] [--subdivide <0..4>]\n";
    if (argc == 2 && (std::wstring(argv[1]) == L"--help" || std::wstring(argv[1]) == L"-h"))
    {
        std::cout << usage <<
            "Static or skinned glTF 2.0 binary models with embedded PNG/JPEG textures.\n"
            "--displace: real relief (metres, full height range) from each opaque material's height map; its meshes are\n"
            "subdivided first (--subdivide levels, default 2: 16x the triangles) and parallax is turned off there.\n"
            "Existing output files and texture directories are never overwritten.\n";
        return 0;
    }
    e999::ConversionOptions options;
    if (argc < 3 || argc % 2 == 0) { std::cerr << usage; return 2; }
    try
    {
        for (int i = 3; i + 1 < argc; i += 2)
        {
            const std::wstring name = argv[i], value = argv[i + 1];
            if (name == L"--displace") options.displace = std::stof(value);
            else if (name == L"--subdivide") options.subdivide = unsigned(std::stoul(value));
            else { std::cerr << usage; return 2; }
        }
        const auto result = e999::ConvertGlb(argv[1], argv[2], options);
        for (const auto& warning : result.warnings) std::cout << "Warning: " << warning << '\n';
        std::cout << "Converted: " << result.meshes << " meshes, " << result.materials
            << " materials, " << result.objects << " objects.\n";
        return 0;
    }
    catch (const std::exception& error) { std::cerr << "Conversion failed: " << error.what() << '\n'; return 1; }
}
