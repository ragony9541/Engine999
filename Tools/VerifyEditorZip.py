"""Check an exported editor ZIP against the exact Release runtime used to build it."""
import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
from zipfile import ZipFile

parser = argparse.ArgumentParser()
parser.add_argument("archive", type=Path)
parser.add_argument("runtime", type=Path)
parser.add_argument("--extract", type=Path)
args = parser.parse_args()
required = {
    "Editor.exe", "Engine.exe", "GameLauncher.exe", "GameExporter.exe", "HairConverter.exe", "EyeConverter.exe",
    "PhysXGpu.dll", "Qt6Widgets.dll", "platforms/qwindows.dll", "Runtime/ruby/bin/ruby.exe",
    "Assets/Studio/Worker.rb", "Assets/Editor/Theme.qss", "Docs/EditorUserGuide.md",
    "Docs/RTCharacters.md", "Docs/RTTextureFiltering.md", "Docs/Release-1.4.0.1.md", "Docs/Release-1.5.0.0.md", "Docs/GpuCompatibility.md",
    "Shaders/PureRt.cso", "Shaders/PureRtGiSpatial.cso", "Shaders/PureRtPtInitial.cso",
    "Shaders/SHARC.license.txt", "Shaders/RTXCR-Material-Library-eb184f96.license.txt",
    "Shaders/RTXCR-Geometry-Library-d6886b9f.license.txt", "Shaders/RTXTF-Library-771b42b2.license.txt",
    # Game-system libraries (navmesh, EXR, OGG, import tangents).
    "recastnavigation.license.txt", "tinyexr.license.txt", "miniz.license.txt", "stb.license.txt", "mikktspace.license.txt",
    # NVIDIA Flow fluids (Engine999 D3D12 backend) and the PhysX/Flow BSD-3 notice.
    "nvflow.dll", "nvflowext.dll", "physx-flow.license.txt", "Docs/FlowD3D12.md",
}
manifest = {}
if (args.runtime / "omm-lib.dll").is_file():
    required.update({"omm-lib.dll", "omm.license.txt", "Docs/OMM.md"})
if (args.runtime / "libntc.dll").is_file():
    required.update({"libntc.dll", "ntc.license.txt", "ntc.thirdparty.txt", "Docs/NTC.md", "Shaders/PureRtNtc.cso"})
if (args.runtime / "Shaders/RtHairResolve.cso").is_file():
    required.add("Shaders/RtHairResolve.cso")
if (args.runtime / "Shaders/PureRtSer.cso").is_file():
    required.update({"Docs/SER.md", "Shaders/PureRtSer.cso"})
    for variant in ("Nrc", "Sharc"):
        shader = f"Shaders/PureRt{variant}Ser.cso"
        if (args.runtime / shader).is_file():
            required.add(shader)
if (args.runtime / "NRC_D3D12.dll").is_file():
    required.update({
        "NRC_D3D12.dll", "cudart64_12.dll", "nvrtc-builtins64_128.dll", "nvrtc64_120_0.dll",
        "nrc.license.txt", "Docs/NRC.md", "Assets/Studio/Engine.rb",
        "Shaders/PureRtNrcUpdate.cso", "Shaders/PureRtNrcQuery.cso", "Shaders/PureRtNrcComposite.cso",
    })
if (args.runtime / "D3D12Preview/D3D12Core.dll").is_file():
    # Experimental RTX Neural Shading: development kit only (never in exported games).
    required.update({
        "D3D12Preview/D3D12Core.dll", "D3D12Preview/d3d12SDKLayers.dll", "D3D12Preview/agility-preview.license.txt",
        "Assets/Neural/disney.ns.bin", "Assets/Neural/rtxns.license.txt", "Shaders/PureRtNeural.cso", "Docs/NeuralShading.md",
    })
with ZipFile(args.archive) as archive:
    seen = set()
    for entry in archive.infolist():
        path = PurePosixPath(entry.filename)
        if path.is_absolute() or ".." in path.parts or not path.parts or path.parts[0] != "EngineStudio":
            raise RuntimeError("Unexpected ZIP path: " + entry.filename)
        if entry.is_dir():
            continue
        relative = str(PurePosixPath(*path.parts[1:]))
        if relative in seen:
            raise RuntimeError("Duplicate ZIP entry: " + relative)
        seen.add(relative)
        source_relative = "Assets/Editor/Licenses/PhysX.txt" if relative == "Licenses/PhysX.txt" else relative
        source = args.runtime / source_relative
        if not source.is_file():
            raise RuntimeError("ZIP entry has no Release source: " + relative)
        data = archive.read(entry)  # ZipFile verifies CRC while reading.
        digest = hashlib.sha256(data).hexdigest()
        if digest != hashlib.sha256(source.read_bytes()).hexdigest():
            raise RuntimeError("ZIP differs from Release runtime: " + relative)
        manifest[relative] = {"bytes": len(data), "sha256": digest}
    if missing := required - seen:
        raise RuntimeError("Missing required files: " + ", ".join(sorted(missing)))
    if any(Path(name).suffix.lower() in {".pdb", ".obj", ".lib"} or Path(name).name.endswith("Tests.exe") for name in seen):
        raise RuntimeError("Development/test binaries found in distribution")
    if args.extract:
        destination = args.extract.resolve()
        if destination.exists() and any(destination.iterdir()):
            raise RuntimeError("Extraction requires an empty or new folder")
        destination.mkdir(parents=True, exist_ok=True)
        archive.extractall(destination)
archive_hash = hashlib.sha256(args.archive.read_bytes()).hexdigest()
args.archive.with_suffix(".manifest.json").write_text(
    json.dumps({"version": "1.5.0.0", "all_requested_rt_features_complete": False,
                "archive_sha256": archive_hash, "files": manifest}, ensure_ascii=False, indent=2), encoding="utf-8")
args.archive.with_suffix(".sha256.txt").write_text(archive_hash + "  " + args.archive.name + "\n", encoding="ascii")
print(f"Verified {len(manifest)} entries: CRC, Release SHA256, runtime/licences, distribution contents.")
print("ZIP SHA256: " + archive_hash)

