#pragma once
// RT cinematic settings (graphics.rt.look / film / camera / lens / volumetric clouds), one struct so the
// script bridge, the editor comparison and the renderer move them together.
//  - look: colour and light style after exposure (natural = the previous engine look).
//  - film: a film-stock style colour response mixed by filmStrength; filmGrain adds luminance grain.
//  - camera: physical exposure from aperture (f-number), shutter speed (s) and ISO. With auto exposure the
//    meter still sets the brightness (aperture priority) and the camera values only drive depth of field,
//    motion blur and grain; without it the exposure is EV100-based (f/16, 1/100 s, ISO 100 = rt.exposure 0).
//  - lens: a lens character (vignetting, distortion, lateral chromatic aberration, bokeh shape, flare ghosts).
//  - volumetric clouds: ray-marched cloud layer for camera rays and cloud shadows on sunlight (coverage =
//    graphics.clouds).
#include <cmath>
#include <stdexcept>
#include <string>
#include <vector>
namespace e999 {
struct RtCinema {
 unsigned look = 0, film = 0, lens = 0, apertureBlades = 0;
 float filmStrength = 1, filmGrain = 0;
 bool camera = false; float aperture = 2.8f, shutterSpeed = 1.f / 60, iso = 100, focalLength = 35;
 float lensFlare = 1;
 bool volumetricClouds = true; float cloudDensity = 1, cloudWind = 8, cloudShadow = .8f;
 bool operator==(const RtCinema& o) const {
  return look == o.look && film == o.film && lens == o.lens && apertureBlades == o.apertureBlades && filmStrength == o.filmStrength && filmGrain == o.filmGrain &&
   camera == o.camera && aperture == o.aperture && shutterSpeed == o.shutterSpeed && iso == o.iso && focalLength == o.focalLength && lensFlare == o.lensFlare &&
   volumetricClouds == o.volumetricClouds && cloudDensity == o.cloudDensity && cloudWind == o.cloudWind && cloudShadow == o.cloudShadow;
 }
 bool operator!=(const RtCinema& o) const { return !(*this == o); }
 static const std::vector<std::string>& Looks() { static const std::vector<std::string> v{"natural", "vivid", "daylight", "summer", "golden_hour", "teal_orange", "bleach_bypass", "cross_process", "game"}; return v; }
 static const std::vector<std::string>& Films() { static const std::vector<std::string> v{"none", "portra", "ektar", "vision3", "velvia", "provia", "eterna", "split_tone"}; return v; }
 static const std::vector<std::string>& Lenses() { static const std::vector<std::string> v{"none", "modern", "vintage", "anamorphic", "wide", "fisheye"}; return v; }
 // EV offset of the camera settings from "sunny 16" (f/16, 1/100 s, ISO 100): + brightens.
 float CameraEv() const { return std::log2(16.f * 16.f / .01f) - std::log2(aperture * aperture / shutterSpeed * 100.f / iso); }
 // Physical aperture radius in metres (focal length / 2N).
 float ApertureRadius() const { return focalLength * .001f / (2 * aperture); }
 void Validate() const {
  auto range = [](float v, float lo, float hi, const char* what) { if (!std::isfinite(v) || v < lo || v > hi) throw std::invalid_argument(what); };
  if (look >= Looks().size() || film >= Films().size() || lens >= Lenses().size()) throw std::invalid_argument("RT cinema: unknown look / film / lens.");
  if (apertureBlades != 0 && (apertureBlades < 3 || apertureBlades > 16)) throw std::invalid_argument("aperture_blades must be 0 (round) or 3..16");
  range(filmStrength, 0, 1, "film_strength must be 0..1"); range(filmGrain, 0, 1, "film_grain must be 0..1");
  range(aperture, .7f, 32, "aperture must be f/0.7..32"); range(shutterSpeed, 1.f / 16000, 30, "shutter_speed must be 1/16000..30 s");
  range(iso, 25, 409600, "iso must be 25..409600"); range(focalLength, 4, 1200, "focal_length must be 4..1200 mm"); range(lensFlare, 0, 2, "lens_flare must be 0..2");
  range(cloudDensity, 0, 4, "cloud_density must be 0..4"); range(cloudWind, 0, 100, "cloud_wind must be 0..100 m/s"); range(cloudShadow, 0, 1, "cloud_shadow must be 0..1");
 }
 // Script bridge (graphics.rt.<key> without the rt_ prefix on the wire: "rt_look" etc.). Returns false for other keys;
 // throws on invalid values. `changed` is set when the value differs.
 bool Assign(const std::string& key, const std::string& value, bool& changed) {
  auto pick = [&](unsigned& target, const std::vector<std::string>& names, const char* what) {
   for (unsigned i = 0; i < names.size(); ++i) if (names[i] == value) { changed = target != i; target = i; return true; }
   std::string list; for (auto& n : names) list += (list.empty() ? ":" : " / :") + n; throw std::runtime_error(std::string(what) + " must be " + list);
  };
  auto flag = [&](bool& target) { if (value != "true" && value != "false") throw std::runtime_error(key + " must be true or false"); const bool next = value == "true"; changed = target != next; target = next; return true; };
  auto number = [&](float& target, float lo, float hi) { size_t used = 0; float n = std::stof(value, &used); if (used != value.size() || !std::isfinite(n) || n < lo || n > hi) throw std::runtime_error(key + " is out of range"); changed = target != n; target = n; return true; };
  if (key == "rt_look") return pick(look, Looks(), "rt.look");
  if (key == "rt_film") return pick(film, Films(), "rt.film");
  if (key == "rt_lens") return pick(lens, Lenses(), "rt.lens");
  if (key == "rt_camera") return flag(camera);
  if (key == "rt_volumetric_clouds") return flag(volumetricClouds);
  if (key == "rt_film_strength") return number(filmStrength, 0, 1);
  if (key == "rt_film_grain") return number(filmGrain, 0, 1);
  if (key == "rt_aperture") return number(aperture, .7f, 32);
  if (key == "rt_shutter_speed") return number(shutterSpeed, 1.f / 16000, 30);
  if (key == "rt_iso") return number(iso, 25, 409600);
  if (key == "rt_focal_length") return number(focalLength, 4, 1200);
  if (key == "rt_lens_flare") return number(lensFlare, 0, 2);
  if (key == "rt_cloud_density") return number(cloudDensity, 0, 4);
  if (key == "rt_cloud_wind") return number(cloudWind, 0, 100);
  if (key == "rt_cloud_shadow") return number(cloudShadow, 0, 1);
  if (key == "rt_aperture_blades") { size_t used = 0; const int n = std::stoi(value, &used); if (used != value.size() || (n != 0 && (n < 3 || n > 16))) throw std::runtime_error("aperture_blades must be 0 or 3..16"); changed = apertureBlades != unsigned(n); apertureBlades = unsigned(n); return true; }
  return false;
 }
};
// Lens characters (rt.lens): vignetting strength, radial distortion k1 (+ barrel), lateral chromatic aberration (fraction
// of the image radius at the corner), cat-eye (optical vignetting of the bokeh towards the edges), bokeh squeeze
// (vertical / horizontal, anamorphic ovals), flare ghost strength, anamorphic streak strength, flare warmth (-1 blue .. 1 warm).
struct LensCharacter { float vignette, distortion, aberration, catEye, squeeze, ghosts, streak, warmth; };
inline LensCharacter LensOf(unsigned lens) {
 static const LensCharacter table[] = {
  {0, 0, 0, 0, 1, 0, 0, 0},              // none: the previous clean image
  {.25f, .01f, .0008f, .15f, 1, .6f, 0, 0},     // modern: coated prime, mild
  {.55f, .02f, .0025f, .6f, 1, 1.4f, 0, .6f},   // vintage: swirly cat-eye bokeh, warm low-contrast flares
  {.35f, -.01f, .0015f, .3f, 1.8f, .9f, 1, -.8f},// anamorphic: oval bokeh, blue horizontal streaks
  {.5f, .08f, .002f, .35f, 1, .8f, 0, 0},       // wide: barrel distortion, heavy corners
  {.65f, .35f, .003f, .4f, 1, .7f, 0, .2f},     // fisheye-like strong barrel
 };
 return table[lens < sizeof(table) / sizeof(table[0]) ? lens : 0];
}
}
