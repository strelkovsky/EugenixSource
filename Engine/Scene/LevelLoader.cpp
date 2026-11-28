#include "LevelLoader.hpp"
#include "FileSystem/FileIO.hpp"
#include "Graphics/GltfLoader.hpp"
#include "SceneLighting.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

namespace Eugenix
{
    namespace
    {
        using Json = nlohmann::json;
        using Vector = std::array<float, 3>;

        void ExpectObject(const Json& value, std::string_view name)
        {
            if (!value.is_object())
                throw std::runtime_error(std::string(name) + " must be an object");
        }

        float Number(const Json& value, std::string_view name)
        {
            if (!value.is_number())
                throw std::runtime_error(std::string(name) + " must be a number");
            const double number = value.get<double>();
            if (!std::isfinite(number) || std::abs(number) > std::numeric_limits<float>::max())
                throw std::runtime_error(std::string(name) + " is out of range");
            return static_cast<float>(number);
        }

        Vector VectorValue(const Json& value, std::string_view name)
        {
            if (!value.is_array() || value.size() != 3)
                throw std::runtime_error(std::string(name) + " must contain three numbers");
            return {Number(value[0], name), Number(value[1], name), Number(value[2], name)};
        }

        float ReadNumber(const Json& object, const char* key, float initial)
        {
            const auto value = object.find(key);
            return value == object.end() ? initial : Number(*value, key);
        }

        Vector ReadVector(const Json& object, const char* key, Vector initial)
        {
            const auto value = object.find(key);
            return value == object.end() ? initial : VectorValue(*value, key);
        }

        float Radians(float degrees)
        {
            return std::remainder(degrees, 360.0f) * (std::numbers::pi_v<float> / 180.0f);
        }

        std::filesystem::path AssetPath(const Json& value, const std::filesystem::path& levelPath)
        {
            if (!value.is_string())
                throw std::runtime_error("Asset path must be a nonempty string");
            const auto& text = value.get_ref<const std::string&>();
            if (text.empty() || text.find('\0') != std::string::npos)
                throw std::runtime_error("Asset path must be a nonempty string");
            const auto asset = std::filesystem::path(std::u8string(text.begin(), text.end()));
            return ResolveFileReference(levelPath, asset);
        }

        SceneCameraSpawn ReadCamera(const Json& object)
        {
            ExpectObject(object, "camera");
            const float pitch = ReadNumber(object, "pitchDegrees", 0.0f);
            if (std::abs(pitch) > 89.0f)
                throw std::runtime_error("camera.pitchDegrees must be between -89 and 89");
            const float orbitDistance = ReadNumber(object, "orbitDistance", 8.5f);
            if (!(orbitDistance > 0.0f))
                throw std::runtime_error("camera.orbitDistance must be positive");
            return {.position = VectorValue(object.at("position"), "camera.position"),
                    .yaw = Radians(ReadNumber(object, "yawDegrees", 0.0f)),
                    .pitch = Radians(pitch),
                    .orbitDistance = orbitDistance};
        }

        DirectionalLight ReadDirectionalLight(const Json& object)
        {
            ExpectObject(object, "directionalLight");
            const float intensity = ReadNumber(object, "intensity", 1.0f);
            if (intensity < 0.0f)
                throw std::runtime_error("directionalLight.intensity must be nonnegative");
            return MakeDirectionalLight(
                VectorValue(object.at("direction"), "directionalLight.direction"),
                intensity,
                ReadVector(object, "shadowCenter", {}),
                ReadVector(object, "shadowHalfExtent", {10.0f, 10.0f, 10.0f}));
        }

        PointLight ReadPointLight(const Json& object)
        {
            ExpectObject(object, "pointLight");
            const float range = Number(object.at("range"), "pointLight.range");
            // Дальняя плоскость должна находиться за ближней плоскостью точечной тени.
            if (!(range > 0.04f))
                throw std::runtime_error("pointLight.range must be greater than 0.04");
            const auto color = ReadVector(object, "color", {1.0f, 1.0f, 1.0f});
            const float intensity = ReadNumber(object, "intensity", 1.0f);
            if (intensity < 0.0f ||
                std::any_of(
                    color.begin(), color.end(), [](float channel) { return channel < 0.0f; }))
                throw std::runtime_error("pointLight color and intensity must be nonnegative");
            return {
                VectorValue(object.at("position"), "pointLight.position"), range, color, intensity};
        }

        Transform ReadTransform(const Json& object)
        {
            const auto scale = ReadVector(object, "scale", {1.0f, 1.0f, 1.0f});
            if (std::any_of(scale.begin(), scale.end(), [](float axis) { return axis == 0.0f; }))
                throw std::runtime_error("scale components must be nonzero");
            return {ReadVector(object, "position", {}),
                    scale,
                    Radians(ReadNumber(object, "yawDegrees", 0.0f)),
                    Radians(ReadNumber(object, "pitchDegrees", 0.0f))};
        }

        void ReadModels(LoadedLevel& level,
                        const Json& models,
                        const std::filesystem::path& levelPath,
                        const IFileSystem* files)
        {
            if (!models.is_array())
                throw std::runtime_error("models must be an array");
            std::unordered_map<std::filesystem::path, std::vector<RenderInstance>> imported;
            for (std::size_t i = 0; i < models.size(); ++i)
            {
                try
                {
                    const auto& entry = models[i];
                    ExpectObject(entry, "model");
                    const auto path = AssetPath(entry.at("path"), levelPath);
                    const auto transform = ReadTransform(entry);
                    auto [model, inserted] = imported.try_emplace(path);
                    if (inserted)
                        model->second = AppendGltf(level.assets, path, files);
                    // Повторные экземпляры делят ресурсы и сохраняют локальные матрицы узлов.
                    for (auto instance : model->second)
                    {
                        instance.transform = transform;
                        level.instances.push_back(std::move(instance));
                    }
                }
                catch (const std::runtime_error& error)
                {
                    throw std::runtime_error("models[" + std::to_string(i) + "]: " + error.what());
                }
                catch (const Json::exception& error)
                {
                    throw std::runtime_error("models[" + std::to_string(i) + "]: " + error.what());
                }
            }
        }
    } // namespace

    LoadedLevel LoadLevel(const std::filesystem::path& path,
                          const std::filesystem::path& environmentOverride,
                          const IFileSystem* files)
    {
        const auto utf8 = path.u8string();
        const std::string label(utf8.begin(), utf8.end());
        try
        {
            const auto bytes = ReadWholeFile(path, files);
            const auto document = Json::parse(bytes);
            ExpectObject(document, "level");
            const auto& version = document.at("version");
            if (!version.is_number_integer() || version != 1)
                throw std::runtime_error("unsupported level version, expected 1");

            LoadedLevel level;
            level.camera = ReadCamera(document.at("camera"));
            level.directionalLight =
                document.contains("directionalLight")
                    ? ReadDirectionalLight(document.at("directionalLight"))
                    : MakeDirectionalLight({0.0f, 1.0f, 0.0f}, 0.0f, {}, {10.0f, 10.0f, 10.0f});
            level.pointLight = document.contains("pointLight")
                                   ? ReadPointLight(document.at("pointLight"))
                                   : PointLight{{}, 1.0f, {1.0f, 1.0f, 1.0f}, 0.0f};

            std::filesystem::path environment;
            if (document.contains("environment"))
                environment = AssetPath(document.at("environment"), path);
            if (!environmentOverride.empty())
                environment = environmentOverride;
            if (!environment.empty())
                level.assets.environment = LoadHdrPanorama(environment, files);
            ReadModels(level, document.at("models"), path, files);
            return level;
        }
        catch (const std::runtime_error& error)
        {
            throw std::runtime_error("Cannot load level " + label + ": " + error.what());
        }
        catch (const Json::exception& error)
        {
            throw std::runtime_error("Cannot load level " + label + ": " + error.what());
        }
        catch (const std::invalid_argument& error)
        {
            throw std::runtime_error("Cannot load level " + label + ": " + error.what());
        }
    }
} // namespace Eugenix
