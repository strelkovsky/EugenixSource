#include "LevelLoader.hpp"
#include "FileSystem/FileIO.hpp"
#include "Graphics/TransformMatrix.hpp"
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

        Transform ReadTransform(const Json& object, Transform base = {})
        {
            const auto scale = ReadVector(object, "scale", base.scale);
            if (std::any_of(scale.begin(), scale.end(), [](float axis) { return axis == 0.0f; }))
                throw std::runtime_error("scale components must be nonzero");
            base.position = ReadVector(object, "position", base.position);
            base.scale = scale;
            if (object.contains("yawDegrees"))
                base.yaw = Radians(Number(object.at("yawDegrees"), "yawDegrees"));
            if (object.contains("pitchDegrees"))
                base.pitch = Radians(Number(object.at("pitchDegrees"), "pitchDegrees"));
            return base;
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

            Transform Place(const Json& object, const Transform* parent = nullptr)
            {
                ExpectObject(object, "model");
                const auto path = AssetPath(object.at("path"), levelPath);
                const auto transform = ReadTransform(object);
                // Повторные экземпляры делят ресурсы и сохраняют локальные матрицы узлов.
                for (auto instance : resources.LoadModel(path))
                {
                    instance.transform = transform;
                    if (parent)
                    {
                        // Матрица модели остаётся локальной относительно сущности.
                        const auto local = MakeTransformMatrix(transform);
                        instance.nodeMatrix =
                            instance.nodeMatrix
                                ? MultiplyTransformMatrices(local, *instance.nodeMatrix)
                                : local;
                        instance.transform = *parent;
                    }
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
            const auto read = [&](const Json& object, const std::string& field, std::size_t index)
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
                const LevelOutput output{target->second, *input, delay};
                level.connectionOrigins.push_back({index, value.is_array(), output});
                return output;
            };

            if (!value.is_array())
                return {read(value, label, 0)};
            if (value.empty())
                throw std::runtime_error(label + " must contain at least one output");
            std::vector<LevelOutput> outputs;
            outputs.reserve(value.size());
            for (std::size_t i = 0; i < value.size(); ++i)
                outputs.push_back(read(value[i], label + "[" + std::to_string(i) + "]", i));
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
                    auto& placement = level.placements.emplace_back();
                    placement.firstInstance = level.instances.size();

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
                        placement.objectIndex = level.doors.size();
                        placement.referenceBounds = collider;
                        level.doors.push_back({first,
                                               level.instances.size() - first,
                                               closed,
                                               opened,
                                               seconds,
                                               collider,
                                               entityIndex,
                                               offset});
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
                        placement.referenceBounds = bounds;
                        if (type == "button")
                        {
                            placement.objectIndex = level.buttons.size();
                            level.buttons.push_back({bounds});
                        }
                        else
                        {
                            placement.objectIndex = level.triggers.size();
                            level.triggers.push_back({bounds});
                        }
                        if (const auto model = object.find("model"); model != object.end())
                            models.Place(*model, &*level.inspection.entities.back().transform);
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

                    placement.instanceCount = level.instances.size() - placement.firstInstance;
                    const auto& entity = level.inspection.entities.back();
                    if (entity.transform)
                        placement.reference = *entity.transform;
                    if (const auto edited = object.find("transform"); edited != object.end())
                    {
                        if (!entity.transform)
                            throw std::runtime_error("Entity has no transform");
                        ExpectObject(*edited, "transform");
                        ApplyEntityTransform(
                            level, entityIndex, ReadTransform(*edited, placement.reference));
                        if (type == "spawn")
                        {
                            auto& spawn = spawns.at(name);
                            spawn.position = entity.transform->position;
                            spawn.yaw = entity.transform->yaw;
                            spawn.pitch = entity.transform->pitch;
                        }
                    }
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
        const auto entity = kind == LevelTargetKind::Door ? InspectionEntityKind::Door
                                                          : InspectionEntityKind::Relay;
        for (const auto command : LevelInputs(entity))
            if (input == LevelInputName(command))
                return command;
        return std::nullopt;
    }

    std::vector<LevelOutput>& EntityOutputs(LoadedLevel& level, std::size_t entityIndex)
    {
        const auto index = level.placements.at(entityIndex).objectIndex;
        switch (level.inspection.entities.at(entityIndex).kind)
        {
        case InspectionEntityKind::Trigger:
            return level.triggers.at(index).onEnter;
        case InspectionEntityKind::Button:
            return level.buttons.at(index).onUse;
        case InspectionEntityKind::Relay:
            return level.relays.at(index).onTrigger;
        default:
            throw std::logic_error("Entity has no outputs");
        }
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
            if (const auto& camera = document.at("camera"); camera.contains("spawn"))
            {
                const auto& name = ReadString(camera.at("spawn"), "camera.spawn");
                const auto& entities = level.inspection.entities;
                const auto spawn = std::ranges::find(entities, name, &InspectionEntity::name);
                level.cameraSpawnEntity = static_cast<std::size_t>(spawn - entities.begin());
            }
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

    void SaveLevelEdits(const std::filesystem::path& path,
                        const IFileSystem* files,
                        LoadedLevel& level,
                        std::span<const std::size_t> editedTransforms,
                        std::span<const std::size_t> editedConnections)
    {
        using OrderedJson = nlohmann::ordered_json;
        auto document = OrderedJson::parse(ReadWholeFile(path, files));
        auto& entities = document.at("entities");
        if (document.at("version") != 1 || !entities.is_array())
            throw std::runtime_error("The level format changed on disk");
        constexpr std::array types{"spawn", "trigger", "button", "relay", "door"};
        constexpr float degrees = 180.0f / std::numbers::pi_v<float>;
        const auto findEntity = [&](std::size_t index) -> OrderedJson&
        {
            const auto& entity = level.inspection.entities[index];
            OrderedJson* entry = nullptr;
            for (auto& candidate : entities)
            {
                if (!candidate.is_object() || candidate.value("name", std::string{}) != entity.name)
                    continue;
                if (entry || candidate.value("type", std::string{}) !=
                                 types[static_cast<std::size_t>(entity.kind)])
                    throw std::runtime_error("Entity changed on disk: " + entity.name);
                entry = &candidate;
            }
            if (!entry)
                throw std::runtime_error("Entity is missing on disk: " + entity.name);
            return *entry;
        };

        // Перечитываем файл, чтобы сохранить другие поля и правки в соседних сущностях.
        for (const auto index : editedTransforms)
        {
            const auto& entity = level.inspection.entities[index];
            auto& fields = findEntity(index)["transform"];
            if (fields.is_null())
                fields = OrderedJson::object();
            if (!fields.is_object())
                throw std::runtime_error("Invalid transform on disk: " + entity.name);
            const auto& transform = *entity.transform;
            fields["position"] = transform.position;
            fields["yawDegrees"] = transform.yaw * degrees;
            fields["pitchDegrees"] = transform.pitch * degrees;
            if (entity.kind != InspectionEntityKind::Spawn)
                fields["scale"] = transform.scale;
        }
        for (const auto index : editedConnections)
        {
            const auto& connection = level.inspection.connections[index];
            const auto& origin = level.connectionOrigins[index];
            auto& source = findEntity(connection.source);
            const auto event = source.find(connection.output);
            const auto changed = [&]
            {
                return std::runtime_error(
                    "Output changed on disk: " + level.inspection.entities[connection.source].name +
                    "." + connection.output + "[" + std::to_string(origin.outputIndex) + "]");
            };
            if (event == source.end() || event->is_array() != origin.isArray ||
                (origin.isArray && origin.outputIndex >= event->size()))
                throw changed();
            auto& output = origin.isArray ? event->at(origin.outputIndex) : *event;
            const auto& originalTarget =
                level.inspection.entities[origin.saved.target.entityIndex].name;
            if (!output.is_object() || output.value("target", std::string{}) != originalTarget ||
                output.value("input", std::string{}) != LevelInputName(origin.saved.input) ||
                output.value("delaySeconds", 0.0f) != origin.saved.delaySeconds)
                throw changed();
            // Цель тоже могла быть переименована после загрузки уровня.
            (void)findEntity(connection.target);
            output["target"] = level.inspection.entities[connection.target].name;
            output["input"] = connection.input;
            output["delaySeconds"] = connection.delaySeconds;
        }
        const auto output = document.dump(4) + '\n';
        WriteWholeFileAtomic(
            path, {reinterpret_cast<const std::uint8_t*>(output.data()), output.size()}, files);
        for (const auto index : editedConnections)
        {
            auto& origin = level.connectionOrigins[index];
            origin.saved = EntityOutputs(
                level, level.inspection.connections[index].source)[origin.outputIndex];
        }
    }
} // namespace Eugenix
