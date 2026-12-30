#include <gracia_demo/scene.hpp>

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cctype>
#include <cstdint>

namespace {

std::string lowerStr(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

BBox toBBox(const GraciaBBox& b) {
  const glm::vec3 lo(b.min[0], b.min[1], b.min[2]);
  const glm::vec3 hi(b.max[0], b.max[1], b.max[2]);
  return (lo == glm::vec3(0.0f) && hi == glm::vec3(0.0f)) ? BBox {} : BBox {lo, hi};
}

uint32_t clampU32(uint64_t v) { return v > UINT32_MAX ? UINT32_MAX : (uint32_t)v; }

std::string urlName(const std::string& url) {
  const auto slash = url.find_last_of('/');
  const std::string name = slash == std::string::npos ? url : url.substr(slash + 1);
  return name.empty() ? url : name;
}

}  // namespace

std::unique_ptr<Scene> Scene::create(const gracia::Context& context,
                                     const std::filesystem::path& path) {
  const std::string ext = lowerStr(path.extension().string());
  gracia::Scene scene;
  if (ext == ".ply") scene = gracia::Scene::openPlyFile(context, path);
  else if (ext == ".sog") scene = gracia::Scene::openSogFile(context, path);
  else if (ext == ".guf") scene = gracia::Scene::openGufFile(context, path);
  else if (ext == ".grv") scene = gracia::Scene::openGrvFile(context, path);
  else if (ext == ".mint") scene = gracia::Scene::openMintFile(context, path);
  if (!scene) return nullptr;
  return std::make_unique<Scene>(Scene{std::move(scene), path.filename().string()});
}

std::unique_ptr<Scene> Scene::createStream(const gracia::Context& context,
                                           const std::string& url,
                                           const std::string& token) {
  const std::string base = lowerStr(url.substr(0, url.find_first_of("?#")));
  gracia::Scene scene;
  if (!token.empty()) scene = gracia::Scene::openMintApi(context, url, token);
  else if (base.ends_with(".mint")) scene = gracia::Scene::openMintStream(context, url);
  else scene = gracia::Scene::openGrvStream(context, url);
  if (!scene) return nullptr;
  return std::make_unique<Scene>(Scene{std::move(scene), urlName(url)});
}

BBox Scene::boundingBox() const { return toBBox(sdk.bbox()); }
BBox Scene::adaptiveBBox() const { return toBBox(sdk.adaptiveBBox()); }

std::optional<glm::vec3> Scene::pivot() const {
  const auto p = sdk.pivot();
  if (!p) return std::nullopt;
  return glm::vec3((*p)[0], (*p)[1], (*p)[2]);
}

std::optional<BBox> Scene::portalBBox() const {
  const auto b = sdk.portalBBox();
  if (!b) return std::nullopt;
  const BBox box = toBBox(*b);
  return box.valid() ? std::optional(box) : std::nullopt;
}

std::optional<glm::mat4> Scene::portalFollow() const {
  const auto m = sdk.portalFollow();
  if (!m) return std::nullopt;
  return glm::make_mat4(m->data());
}

void Scene::setTransform(const glm::mat4& m) { sdk.setTransform(glm::value_ptr(m)); }

// --- SceneGroup -------------------------------------------------------------

BBox SceneGroup::boundingBox() const {
  BBox b;
  for (const auto& s : scenes_) b = b.unite(s->boundingBox());
  return b;
}

BBox SceneGroup::adaptiveBBox() const {
  BBox b;
  for (const auto& s : scenes_) b = b.unite(s->adaptiveBBox());
  return b;
}

uint32_t SceneGroup::splatsCount() const {
  uint64_t total = 0;
  for (const auto& s : scenes_) total += s->sdk.splatsCount();
  return clampU32(total);
}

double SceneGroup::duration() const {
  double d = 0;
  for (const auto& s : scenes_) {
    const double sd = s->sdk.duration();
    if (sd > 0 && (d == 0 || sd < d)) d = sd;
  }
  return d;
}

bool SceneGroup::isSettled() const {
  for (const auto& s : scenes_)
    if (!s->sdk.isSettled()) return false;
  return true;
}

bool SceneGroup::hasDynamic() const {
  for (const auto& s : scenes_)
    if (s->sdk.isDynamic()) return true;
  return false;
}

std::optional<GraciaPose> SceneGroup::viewpoint(GraciaViewpoint display) const {
  for (const auto& s : scenes_)
    if (auto v = s->sdk.viewpoint(display)) return v;
  return std::nullopt;
}

std::optional<glm::vec3> SceneGroup::pivot() const {
  return scenes_.size() == 1 ? scenes_[0]->pivot() : std::nullopt;
}

std::optional<BBox> SceneGroup::portalBBox() const {
  return scenes_.size() == 1 ? scenes_[0]->portalBBox() : std::nullopt;
}

std::optional<glm::mat4> SceneGroup::portalFollow() const {
  return scenes_.size() == 1 ? scenes_[0]->portalFollow() : std::nullopt;
}

void SceneGroup::setTransform(const glm::mat4& m) {
  for (auto& s : scenes_) s->setTransform(m);
}

void SceneGroup::setTime(double t) {
  for (auto& s : scenes_) s->sdk.setTime(t);
}

void SceneGroup::setSpeed(double s) {
  for (auto& scene : scenes_) scene->sdk.setSpeed(s);
}

void SceneGroup::setVolume(float v) {
  for (auto& s : scenes_) s->sdk.setVolume(v);
}

bool SceneGroup::pump() {
  bool ready = true;
  for (auto& s : scenes_) ready = s->sdk.pump() && ready;  // pump all; don't short-circuit
  return ready;
}

void SceneGroup::setPlaybackRange(double start, double end) {
  for (auto& s : scenes_) s->sdk.setPlaybackRange(start, end);
}

void SceneGroup::setFlag(const std::string& key, bool value) {
  for (auto& s : scenes_) s->sdk.setFlag(key.c_str(), value);
}
