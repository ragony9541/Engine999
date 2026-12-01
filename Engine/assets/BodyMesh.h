#pragma once
#include "HumanBody.h"
#include <filesystem>
#include <string>
#include <vector>
namespace e999 {
// Character creator stage 2+: turns a .e999body into a finished, skinned E999 model.
//  - Body: an implicit (signed distance) surface sculpted from anatomical masses placed on the skeleton (rib cage,
//    abdomen, pelvis, glutes, deltoids, limb muscles, hands, feet, cranium, jaw, cheekbones, nose, lips, ears,
//    eye sockets), smooth-blended and polygonised with surface nets at `cell` metres, then projected back onto the
//    surface. Every slider changes the masses, so the mesh follows the values without morph targets (no runtime
//    morph budget is used: body shape is baked).
//  - Skin weights: up to 4 bones per vertex from the distance to each bone segment (falloff scaled by that segment's
//    thickness, so fingers stay separate and the spine bends smoothly); twist helpers share the outer half of a limb.
//  - Eyes: sclera, iris and pupil meshes on the eye bones. Lips: a separate lip-coloured mesh.
//  - Parts: built-in hair (an implicit volume over the cranium) and clothing (shells offset from the body over the
//    regions their bones cover; the body under a garment is removed so it cannot poke through), plus file parts.
//  - Custom base: a project .E999 body made on this skeleton (for example sculpted in Blender from SaveGlb output)
//    replaces the generated body; FitToSkeleton moves it onto the current proportions.
struct CharacterBuildOptions {
 float cell = .006f; // surface resolution in metres (.009 preview, .006 game, .004 hero)
 std::filesystem::path projectRoot; // needed for file parts and a custom base
 bool parts = true, eyes = true;
 bool headOnly = false; // development: polygonise only the head (allows cells down to 0.8 mm)
};
struct CharacterBuild { ModelAsset model; BodySkeleton skeleton; std::vector<std::string> warnings; size_t triangles = 0; };
CharacterBuild BuildCharacter(const HumanBody&, const CharacterBuildOptions& = {});
// Re-binds a model made on another body with the same bone names onto `skeleton`: every vertex follows its bones from
// their old joint centres (from the model's inverse bind matrices) to the new ones, stretched along each bone by the
// length ratio. The model's bones become the skeleton's bones (identity bind rotations); clips are dropped.
void FitToSkeleton(ModelAsset& model, const BodySkeleton& skeleton); // throws when a skinned bone name is unknown
// Writes a binary glTF 2.0 (meshes, skin, materials as factors) for editing in Blender; E999Converter reads it back.
void SaveGlb(const std::filesystem::path&, const ModelAsset&);
}
