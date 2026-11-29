#include "LevelLoader.hpp"
#include "FileSystem/FileIO.hpp"
#include "Resources/ResourceCache.hpp"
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
#include <unordered_set>
#include <utility>

namespace Eugenix
{
    namespace
    {
        using Json = nlohmann::json;
        using Vector = std::array<float, 3>;
        using Spawns = std::unordered_map<std::string, SceneCameraSpawn>;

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

        const std::string& ReadString(const Json& value, std::string_view name)
        {
            if (!value.is_string())
                throw std::runtime_error(std::string(name) + " must be a nonempty string");
            const auto& text = value.get_ref<const std::string&>();
            if (text.empty() || text.find('\0') != std::string::npos)
                throw std::runtime_error(std::string(name) + " must be a nonempty string");
            return text;
        }

        std::filesystem::path AssetPath(const Json& value, const std::filesystem::path& levelPath)
        {
            const auto& text = ReadString(value, "Asset path");
            const auto asset = std::filesystem::path(std::u8string(text.begin(), text.end()));
            return ResolveFileReference(levelPath, asset);
        }

        SceneCameraSpawn ReadCameraPose(const Json& object, SceneCameraSpawn camera = {})
        {
            if (const auto position = object.find("position"); position != object.end())
                camera.position = VectorValue(*position, "position");
            if (!camera.position)
                throw std::runtime_error("position is required");
            if (const auto yaw = object.find("yawDegrees"); yaw != object.end())
                camera.yaw = Radians(Number(*yaw, "yawDegrees"));
            if (const auto pitch = object.find("pitchDegrees"); pitch != object.end())
            {
                const float degrees = Number(*pitch, "pitchDegrees");
                if (std::abs(degrees) > 89.0f)
                    throw std::runtime_error("pitchDegrees must be between -89 and 89");
                camera.pitch = Radians(degrees);
            }
            camera.orbitDistance = ReadNumber(object, "orbitDistance", camera.orbitDistance);
            if (!(camera.orbitDistance > 0.0f))
                throw std::runtime_error("camera.orbitDistance must be positive");
            return camera;
        }

        SceneCameraSpawn ReadCamera(const Json& object, const Spawns& spawns)
        {
            ExpectObject(object, "camera");
            const auto spawn = object.find("spawn");
            if (spawn == object.end())
                return ReadCameraPose(object);
            if (object.contains("position"))
                throw std::runtime_error("camera must specify either position or spawn");
            const auto& name = ReadString(*spawn, "camera.spawn");
            const auto start = spawns.find(name);
            if (start == spawns.end())
                throw std::runtime_error("camera.spawn does not refer to a spawn: " + name);
            return ReadCameraPose(object, start->second);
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

        Vector OffsetPosition(Vector position, const Vector& offset)
        {
            for (std::size_t axis = 0; axis < position.size(); ++axis)
            {
                position[axis] += offset[axis];
                if (!std::isfinite(position[axis]))
                    throw std::runtime_error("position with offset is out of range");
            }
            return position;
        }

        struct ModelPlacements
        {
            LoadedLevel& level;
            const std::filesystem::path& levelPath;
            ResourceCache& resources;

            Transform Place(const Json& object, const Vector& origin = {})
            {
                ExpectObject(object, "model");
                const auto path = AssetPath(object.at("path"), levelPath);
                auto transform = ReadTransform(object);
                transform.position = OffsetPosition(transform.position, origin);
                // Повторные экземпляры делят ресурсы и сохраняют локальные матрицы узлов.
                for (auto instance : resources.LoadModel(path))
                {
                    instance.transform = transform;
                    level.instances.push_back(std::move(instance));
                }
                return transform;
            }
        };

        template <typename ReadEntry>
        void ReadArray(const Json& array, std::string_view label, ReadEntry read)
        {
            if (!array.is_array())
                throw std::runtime_error(std::string(label) + " must be an array");
            for (std::size_t i = 0; i < array.size(); ++i)
            {
                try
                {
                    read(array[i], i);
                }
                catch (const std::exception& error)
                {
                    throw std::runtime_error(std::string(label) + "[" + std::to_string(i) +
                                             "]: " + error.what());
                }
            }
        }

        AxisAlignedBox ReadBox(const Json& object, const Vector& center)
        {
            const auto halfExtent = VectorValue(object.at("halfExtent"), "halfExtent");
            if (std::any_of(
                    halfExtent.begin(), halfExtent.end(), [](float half) { return half <= 0.0f; }))
                throw std::runtime_error("halfExtent components must be positive");
            const auto minimum =
                OffsetPosition(center, {-halfExtent[0], -halfExtent[1], -halfExtent[2]});
            const auto maximum = OffsetPosition(center, halfExtent);
            for (std::size_t axis = 0; axis < center.size(); ++axis)
                if (minimum[axis] >= maximum[axis])
                    throw std::runtime_error("Box bounds collapse at this position");
            return {minimum, maximum};
        }

        PlayerMovementSettings ReadPlayer(const Json& object)
        {
            ExpectObject(object, "player");
            PlayerMovementSettings player;
            player.halfWidth = ReadNumber(object, "halfWidth", player.halfWidth);
            player.height = ReadNumber(object, "height", player.height);
            player.eyeHeight = ReadNumber(object, "eyeHeight", player.eyeHeight);
            player.speed = ReadNumber(object, "speed", player.speed);
            player.stepHeight = ReadNumber(object, "stepHeight", player.stepHeight);
            if (player.halfWidth <= 0.0f || player.height <= 0.0f || player.eyeHeight <= 0.0f ||
                player.eyeHeight > player.height || player.speed <= 0.0f ||
                player.stepHeight < 0.0f)
                throw std::runtime_error("Invalid player dimensions, speed or step height");
            return player;
        }

        std::vector<LevelOutput> ReadOutputs(const Json& value,
                                             const std::string& label,
                                             std::size_t source,
                                             LoadedLevel& level)
        {
            const auto read = [&](const Json& object, const std::string& field)
            {
                ExpectObject(object, field);
                const auto& name = ReadString(object.at("target"), field + ".target");
                const auto target = level.targets.find(name);
                if (target == level.targets.end())
                    throw std::runtime_error(field +
                                             ".target does not name an input target: " + name);
                const auto& inputName = ReadString(object.at("input"), field + ".input");
                const auto input = FindLevelInput(target->second.kind, inputName);
                if (!input)
                    throw std::runtime_error(field + ".input is unsupported by " + name + ": " +
                                             inputName);
                float delay = 0.0f;
                if (const auto setting = object.find("delaySeconds"); setting != object.end())
                {
                    delay = Number(*setting, field + ".delaySeconds");
                    if (delay < 0.0f)
                        throw std::runtime_error(field + ".delaySeconds must be nonnegative");
                }
                level.inspection.connections.push_back(
                    {source, target->second.entityIndex, label, inputName, delay});
                return LevelOutput{target->second, *input, delay};
            };

            if (!value.is_array())
                return {read(value, label)};
            if (value.empty())
                throw std::runtime_error(label + " must contain at least one output");
            std::vector<LevelOutput> outputs;
            outputs.reserve(value.size());
            for (std::size_t i = 0; i < value.size(); ++i)
                outputs.push_back(read(value[i], label + "[" + std::to_string(i) + "]"));
            return outputs;
        }

        Spawns ReadEntities(const Json& entities, ModelPlacements& models)
        {
            Spawns spawns;
            std::unordered_set<std::string> names;
            auto& level = models.level;
            ReadArray(
                entities,
                "entities",
                [&](const Json& object, std::size_t entityIndex)
                {
                    ExpectObject(object, "entity");
                    const auto& type = ReadString(object.at("type"), "type");
                    const auto& name = ReadString(object.at("name"), "name");
                    if (!names.insert(name).second)
                        throw std::runtime_error("Duplicate entity name: " + name);

                    if (type == "spawn")
                    {
                        auto spawn = ReadCameraPose(object);
                        level.inspection.entities.push_back({name,
                                                             InspectionEntityKind::Spawn,
                                                             Transform{.position = *spawn.position,
                                                                       .yaw = spawn.yaw,
                                                                       .pitch = spawn.pitch}});
                        spawns.emplace(name, std::move(spawn));
                    }
                    else if (type == "door")
                    {
                        const float seconds = ReadNumber(object, "openSeconds", 1.0f);
                        if (seconds <= 0.0f)
                            throw std::runtime_error("openSeconds must be positive");
                        const auto offset = VectorValue(object.at("openOffset"), "openOffset");
                        const auto first = level.instances.size();
                        const auto transform = models.Place(object.at("model"));
                        const auto& closed = transform.position;
                        const auto opened = OffsetPosition(closed, offset);
                        if (opened == closed)
                            throw std::runtime_error("openOffset must move the door");
                        std::optional<AxisAlignedBox> collider;
                        if (const auto shape = object.find("collider"); shape != object.end())
                        {
                            ExpectObject(*shape, "collider");
                            const auto center = ReadVector(*shape, "position", {});
                            collider = ReadBox(*shape, OffsetPosition(closed, center));
                            // Проверяем и конечное положение движущегося объёма.
                            (void)ReadBox(*shape, OffsetPosition(opened, center));
                        }
                        level.targets.emplace(
                            name,
                            LevelTarget{LevelTargetKind::Door, level.doors.size(), entityIndex});
                        level.doors.push_back({first,
                                               level.instances.size() - first,
                                               closed,
                                               opened,
                                               seconds,
                                               collider,
                                               entityIndex});
                        level.inspection.entities.push_back(
                            {name, InspectionEntityKind::Door, transform});
                    }
                    else if (type == "trigger" || type == "button")
                    {
                        const auto center = VectorValue(object.at("position"), "position");
                        const auto bounds = ReadBox(object, center);
                        const auto kind = type == "button" ? InspectionEntityKind::Button
                                                           : InspectionEntityKind::Trigger;
                        level.inspection.entities.push_back(
                            {name, kind, Transform{.position = center}});
                        if (type == "button")
                            level.buttons.push_back({bounds});
                        else
                            level.triggers.push_back({bounds});
                        if (const auto model = object.find("model"); model != object.end())
                            models.Place(*model, center);
                    }
                    else if (type == "relay")
                    {
                        level.targets.emplace(
                            name,
                            LevelTarget{LevelTargetKind::Relay, level.relays.size(), entityIndex});
                        level.relays.emplace_back();
                        level.inspection.entities.push_back(
                            {name, InspectionEntityKind::Relay, {}});
                    }
                    else
                        throw std::runtime_error("Unknown entity type: " + type);
                });

            // К этому моменту известны все имена, включая цели, объявленные ниже отправителя.
            std::size_t trigger = 0;
            std::size_t button = 0;
            std::size_t relay = 0;
            ReadArray(entities,
                      "entities",
                      [&](const Json& object, std::size_t entityIndex)
                      {
                          const auto& type = object.at("type").get_ref<const std::string&>();
                          if (type == "trigger")
                              level.triggers[trigger++].onEnter =
                                  ReadOutputs(object.at("onEnter"), "onEnter", entityIndex, level);
                          else if (type == "button")
                              level.buttons[button++].onUse =
                                  ReadOutputs(object.at("onUse"), "onUse", entityIndex, level);
                          else if (type == "relay")
                              level.relays[relay++].onTrigger = ReadOutputs(
                                  object.at("onTrigger"), "onTrigger", entityIndex, level);
                      });
            return spawns;
        }
    } // namespace

    std::optional<LevelInput> FindLevelInput(LevelTargetKind kind, std::string_view input)
    {
        if (kind == LevelTargetKind::Relay)
            return input == "trigger" ? std::optional{LevelInput::Trigger} : std::nullopt;
        if (input == "open")
            return LevelInput::Open;
        if (input == "close")
            return LevelInput::Close;
        if (input == "toggle")
            return LevelInput::Toggle;
        return std::nullopt;
    }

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
            ResourceCache resources(level.assets, files);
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
                resources.LoadEnvironment(environment);
            ModelPlacements models{level, path, resources};
            ReadArray(document.at("models"),
                      "models",
                      [&](const Json& model, std::size_t) { models.Place(model); });
            const auto spawns = document.contains("entities")
                                    ? ReadEntities(document.at("entities"), models)
                                    : Spawns{};
            level.camera = ReadCamera(document.at("camera"), spawns);
            if (const auto player = document.find("player"); player != document.end())
                level.player = ReadPlayer(*player);
            if (const auto colliders = document.find("colliders"); colliders != document.end())
            {
                ReadArray(*colliders,
                          "colliders",
                          [&](const Json& box, std::size_t)
                          {
                              ExpectObject(box, "collider");
                              level.colliders.push_back(
                                  ReadBox(box, VectorValue(box.at("position"), "position")));
                          });
            }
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
