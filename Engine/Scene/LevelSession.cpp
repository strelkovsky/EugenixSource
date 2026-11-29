#include "LevelScene.hpp"
#include "FileSystem/FileIO.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>
#include <unordered_set>

namespace Eugenix
{
    namespace
    {
        using Json = nlohmann::json;
        constexpr int SessionVersion = 1;
        constexpr std::size_t MaxSessionBytes = 8 * 1024 * 1024;

        template <std::size_t Size>
        std::array<float, Size> ReadVector(const Json& object, const char* name)
        {
            const auto& value = object.at(name);
            if (!value.is_array() || value.size() != Size)
                throw std::runtime_error(std::string("Invalid session vector: ") + name);
            const auto vector = value.get<std::array<float, Size>>();
            if (!std::ranges::all_of(vector,
                                     [](float component) { return std::isfinite(component); }))
                throw std::runtime_error(std::string("Invalid session vector: ") + name);
            return vector;
        }

        const Json& ReadArray(const Json& object, const char* name)
        {
            const auto& value = object.at(name);
            if (!value.is_array())
                throw std::runtime_error(std::string("Invalid session array: ") + name);
            return value;
        }
    } // namespace

    bool LevelScene::SaveSession(const std::filesystem::path& path) const
    {
        const auto map = NormalizeFilePath(path_).generic_u8string();
        const auto [position, yaw, pitch] = camera_.GetFreePose();
        Json session{{"version", SessionVersion},
                     {"map", std::string(map.begin(), map.end())},
                     {"camera", {{"position", position}, {"yaw", yaw}, {"pitch", pitch}}},
                     {"player", nullptr},
                     {"doors", Json::array()},
                     {"animations", Json::array()},
                     {"touchingTriggers", Json::array()},
                     {"pendingInputs", Json::array()}};
        if (player_)
        {
            const auto state = player_->GetState();
            session["player"] = {{"feet", state.feet},
                                 {"horizontalVelocity", state.horizontalVelocity},
                                 {"verticalVelocity", state.verticalVelocity},
                                 {"crouched", state.crouched}};
        }
        for (std::size_t i = 0; i < doors_.size(); ++i)
        {
            const auto& state = doors_[i];
            session["doors"].push_back({{"name", level_.entities[level_.doors[i].entityIndex].name},
                                        {"progress", state.progress},
                                        {"opening", state.opening},
                                        {"blockedClosing", state.blockedClosing},
                                        {"motorPlaying", state.motorPlaying}});
        }
        for (std::size_t i = 0; i < level_.triggers.size(); ++i)
            if (touchingTriggers_[i])
                session["touchingTriggers"].push_back(
                    level_.entities[level_.triggers[i].entityIndex].name);

        for (std::size_t i = 0; i < animations_.size(); ++i)
        {
            const auto& model = level_.animatedModels[i];
            if (!model.entity)
                continue;
            const auto& state = animations_[i];
            Json animation{{"entity", level_.entities[*model.entity].name},
                           {"clip", model.asset->clips[*CurrentClip(i)].name},
                           {"selected", state.clip.has_value()},
                           {"seconds", AnimationTime(i, simulationSeconds_)},
                           {"playing", state.playing}};
            if (state.nextEvent)
                animation["eventRemaining"] = std::max(0.0, *state.nextEvent - simulationSeconds_);
            if (const auto& transition = state.transition)
            {
                Json pose = Json::array();
                for (const auto& node : transition->sourcePose)
                    pose.push_back({{"translation", node.translation},
                                    {"rotation", node.rotation},
                                    {"scale", node.scale}});
                animation["transition"] = {{"duration", transition->duration},
                                           {"elapsed",
                                            std::clamp(simulationSeconds_ - transition->startedAt,
                                                       0.0,
                                                       transition->duration)},
                                           {"sourcePose", std::move(pose)}};
            }
            session["animations"].push_back(std::move(animation));
        }

        // Очередь сохраняется в порядке исполнения. Время отсчитывается от снимка, как при
        // восстановлении FIELD_TIME в Source.
        for (const auto& [at, command] : pendingInputs_)
        {
            Json input{{"target", level_.entities[command.target.entityIndex].name},
                       {"input", command.input},
                       {"remainingSeconds", std::max(0.0, at - simulationSeconds_)}};
            if (!command.parameter.empty())
                input["parameter"] = command.parameter;
            session["pendingInputs"].push_back(std::move(input));
        }
        if (pendingLevel_)
            session["pendingLevel"] = *pendingLevel_;

        const auto bytes = session.dump(2) + '\n';
        if (bytes.size() > MaxSessionBytes)
            throw std::runtime_error("Session save is too large");
        const auto destination = std::filesystem::absolute(path).lexically_normal();
        std::filesystem::create_directories(destination.parent_path());
        WriteResolvedFileAtomic(destination,
                                {reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()},
                                FileWriteMode::CreateOrReplace);
        return true;
    }

    void LevelScene::LoadSession(const std::filesystem::path& path,
                                 SystemRegistry& systems,
                                 IRenderer& renderer)
    {
        const auto session = Json::parse(ReadWholeFile(path, nullptr, MaxSessionBytes));
        if (!session.at("version").is_number_integer() || session.at("version") != SessionVersion)
            throw std::runtime_error("Unsupported session save version");
        const auto map = session.at("map").get<std::string>();
        if (map.empty() || map.find('\0') != std::string::npos)
            throw std::runtime_error("Session save has an invalid map path");

        // Загружаем карту и проверяем снимок отдельно. Текущая сцена меняется только после успеха.
        LevelScene replacement(std::filesystem::path(std::u8string(map.begin(), map.end())),
                               environmentOverride_,
                               log_,
                               classes_);
        replacement.PrepareLevel(systems);
        const auto& doors = ReadArray(session, "doors");
        if (doors.size() != replacement.doors_.size())
            throw std::runtime_error("Saved doors do not match the map");
        std::vector<bool> restoredDoors(doors.size());
        for (const auto& door : doors)
        {
            const auto name = door.at("name").get<std::string>();
            const auto found = replacement.level_.targets.find(name);
            if (found == replacement.level_.targets.end() ||
                found->second.kind != LevelTargetKind::Door || restoredDoors[found->second.index])
                throw std::runtime_error("Saved door does not match the map: " + name);
            const auto index = found->second.index;
            auto& state = replacement.doors_[index];
            const double progress = door.at("progress").get<double>();
            if (!std::isfinite(progress) || progress < 0.0 || progress > 1.0)
                throw std::runtime_error("Invalid saved door progress: " + name);
            state.progress = progress;
            state.opening = door.at("opening").get<bool>();
            state.blockedClosing = door.at("blockedClosing").get<bool>();
            state.motorPlaying = door.at("motorPlaying").get<bool>();
            replacement.ApplyDoorPose(index, replacement.GetDoorPose(index, progress));
            restoredDoors[index] = true;
        }

        const auto& camera = session.at("camera");
        FreeCameraPose pose{ReadVector<3>(camera, "position"),
                            camera.at("yaw").get<float>(),
                            camera.at("pitch").get<float>()};
        if (!std::isfinite(pose.yaw) || !(std::abs(pose.pitch) < std::numbers::pi_v<float> * 0.5f))
            throw std::runtime_error("Invalid saved camera angles");
        const auto& player = session.at("player");
        if (player.is_null() == replacement.player_.has_value())
            throw std::runtime_error("Saved player does not match the map");
        if (auto& controller = replacement.player_)
        {
            const auto velocity = player.at("verticalVelocity").get<float>();
            if (!std::isfinite(velocity))
                throw std::runtime_error("Invalid saved player velocity");
            controller->RestoreState({ReadVector<3>(player, "feet"),
                                      ReadVector<2>(player, "horizontalVelocity"),
                                      velocity,
                                      player.at("crouched").get<bool>()});
            const auto bounds = controller->GetBounds();
            if (replacement.collision_.SweepBox(bounds, {}, CollisionLayer::Solid))
                throw std::runtime_error("Saved player overlaps a solid collider");
            replacement.collision_.SetBounds(*replacement.playerCollider_, bounds);
            pose.position = controller->GetEyePosition();
        }
        replacement.camera_.SetFreePose(pose);

        // Сохраняем уже начатый контакт с триггером, чтобы после загрузки не повторился onEnter.
        std::unordered_set<std::string> contacts;
        for (const auto& trigger : ReadArray(session, "touchingTriggers"))
            if (!contacts.insert(trigger.get<std::string>()).second)
                throw std::runtime_error("Duplicate trigger contact in session save");
        for (std::size_t i = 0; i < replacement.level_.triggers.size(); ++i)
        {
            const auto entity = replacement.level_.triggers[i].entityIndex;
            replacement.touchingTriggers_[i] =
                contacts.erase(replacement.level_.entities[entity].name) != 0;
        }
        if (!contacts.empty())
            throw std::runtime_error("Saved trigger contacts do not match the map");

        // Старые снимки загружаются с исходной позой. У новых восстанавливаем и уже пройденные
        // маркеры.
        if (session.contains("animations"))
        {
            std::unordered_set<std::size_t> restored;
            for (const auto& entry : ReadArray(session, "animations"))
            {
                const auto name = entry.at("entity").get<std::string>();
                const auto target = replacement.level_.targets.find(name);
                if (target == replacement.level_.targets.end())
                    throw std::runtime_error("Saved animation target is missing: " + name);
                const auto modelIndex =
                    replacement.level_.placements[target->second.entityIndex].animatedModel;
                if (!modelIndex || !restored.insert(*modelIndex).second)
                    throw std::runtime_error("Invalid saved animation target: " + name);
                const auto& model = replacement.level_.animatedModels[*modelIndex];
                const auto clip = model.FindClip(entry.at("clip").get_ref<const std::string&>());
                const bool selected = entry.value("selected", true);
                if (!model.clip || !clip || (!selected && model.clip != clip))
                    throw std::runtime_error("Saved animation clip does not match the map: " +
                                             name);
                const double duration = model.asset->clips[*clip].duration;
                const double time = entry.at("seconds").get<double>();
                const bool playing = entry.at("playing").get<bool>();
                if (!std::isfinite(time) || time < 0 || time > duration ||
                    (!selected && (playing || time != 0)))
                    throw std::runtime_error("Invalid saved animation time: " + name);
                auto& state = replacement.animations_[*modelIndex];
                state.clip = selected ? clip : std::nullopt;
                state.sampledAt.reset();
                state.playing = playing;
                state.startedAt = -time;
                state.stoppedAt = time;
                if (const auto transition = entry.find("transition"); transition != entry.end())
                {
                    const auto duration = transition->at("duration").get<double>();
                    const auto elapsed = transition->at("elapsed").get<double>();
                    const auto& nodes = ReadArray(*transition, "sourcePose");
                    if (!std::isfinite(duration) || !std::isfinite(elapsed) || elapsed < 0 ||
                        duration < elapsed || nodes.size() != model.asset->nodes.size() ||
                        !selected || (duration == 0 && playing))
                        throw std::runtime_error("Invalid saved animation transition: " + name);
                    // Иерархия и постоянные матрицы берутся из модели, снимок хранит только TRS.
                    auto pose = model.asset->nodes;
                    for (std::size_t i = 0; i < pose.size(); ++i)
                    {
                        pose[i].translation = ReadVector<3>(nodes[i], "translation");
                        pose[i].rotation = ReadVector<4>(nodes[i], "rotation");
                        pose[i].scale = ReadVector<3>(nodes[i], "scale");
                    }
                    state.transition = AnimationTransition{std::move(pose), -elapsed, duration};
                }
                if (const auto event = entry.find("eventRemaining"); event != entry.end())
                {
                    const double remaining = event->get<double>();
                    if (!playing || !model.MarkerFor(*clip) || !std::isfinite(remaining) ||
                        remaining < 0 || remaining > duration)
                        throw std::runtime_error("Invalid saved animation event: " + name);
                    state.nextEvent = remaining;
                }
            }
            replacement.UpdateAnimationPoses(0);
        }

        for (const auto& event : ReadArray(session, "pendingInputs"))
        {
            const double remaining = event.at("remainingSeconds").get<double>();
            if (!std::isfinite(remaining) || remaining < 0.0)
                throw std::runtime_error("Invalid input delay in session save");
            auto output = replacement.MakeOutput(event.at("target").get<std::string>(),
                                                 event.at("input").get<std::string>(),
                                                 0.0f,
                                                 event.value("parameter", std::string{}));
            replacement.pendingInputs_.emplace(
                remaining, PendingInput{output.target, output.input, std::move(output.parameter)});
        }
        if (const auto pending = session.find("pendingLevel"); pending != session.end())
            replacement.pendingLevel_ = pending->get<std::string>();
        InstallLevel(std::move(replacement), renderer);
    }
} // namespace Eugenix
