#pragma once

#include <gracia_demo/math3d.hpp>

#include <gracia/SDK.hpp>

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// A single loaded scene: 3DGS or 4DGS, backed by gracia::Scene.
struct Scene {
  gracia::Scene sdk;
  std::string name;

  static std::unique_ptr<Scene> create(const gracia::Context& context,
                                       const std::filesystem::path& path);
  static std::unique_ptr<Scene> createStream(const gracia::Context& context,
                                             const std::string& url,
                                             const std::string& token);

  BBox boundingBox() const;
  BBox adaptiveBBox() const;
  std::optional<glm::vec3> pivot() const;
  std::optional<BBox> portalBBox() const;
  std::optional<glm::mat4> portalFollow() const;
  void setTransform(const glm::mat4& m);
};

// Several scenes as one: union bbox, summed splat count, one clock.
class SceneGroup {
 public:
  explicit SceneGroup(std::vector<std::unique_ptr<Scene>> scenes)
      : scenes_(std::move(scenes)) {}

  const std::vector<std::unique_ptr<Scene>>& scenes() const { return scenes_; }
  size_t size() const { return scenes_.size(); }
  bool empty() const { return scenes_.empty(); }

  BBox boundingBox() const;
  BBox adaptiveBBox() const;
  uint32_t splatsCount() const;
  double duration() const;
  bool isSettled() const;
  bool hasDynamic() const;
  std::optional<GraciaPose> viewpoint(GraciaViewpoint display) const;
  std::optional<glm::vec3> pivot() const;
  std::optional<BBox> portalBBox() const;
  std::optional<glm::mat4> portalFollow() const;

  void setTransform(const glm::mat4& m);
  void setTime(double t);
  void setSpeed(double s);
  void setVolume(float v);
  bool pump();
  void setPlaybackRange(double start, double end);
  void setFlag(const std::string& key, bool value);

 private:
  std::vector<std::unique_ptr<Scene>> scenes_;
};
