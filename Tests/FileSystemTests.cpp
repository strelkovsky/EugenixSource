#include "Core/SystemRegistry.hpp"
#include "FileSystem/FileIO.hpp"
#include "FileSystem/FileSystemModule.hpp"
#include <array>
#include <fstream>
#include <iostream>
#include <string_view>

namespace
{
    void Check(bool condition, std::string_view message)
    {
        if (!condition)
            throw std::runtime_error(std::string(message));
    }

    template <class Operation> void ExpectFailure(Operation operation, std::string_view message)
    {
        try
        {
            operation();
        }
        catch (const std::runtime_error& error)
        {
            Check(std::string_view(error.what()).find(message) != std::string_view::npos,
                  error.what());
            return;
        }
        throw std::runtime_error("Expected failure: " + std::string(message));
    }
} // namespace

int main(int argc, char** argv)
{
    try
    {
        Check(argc == 2, "A fixture directory is required");
        const auto directory = std::filesystem::absolute(argv[1]);
        const auto assets = directory / "assets";
        std::filesystem::create_directories(assets / "Levels");
        std::ofstream(assets / "data.bin", std::ios::binary) << "abc";
        std::ofstream(directory / "outside.bin", std::ios::binary) << "outside";

        using namespace Eugenix;
        int status = -1;
        Check(CreateInterface("EugenixFileSystem003", &status) == nullptr &&
                  status == static_cast<int>(InterfaceResult::Unsupported),
              "Unsupported interface version must fail");
        Check(CreateInterface(nullptr, nullptr) == nullptr, "Null interface name must fail");

        SystemRegistry systems;
        ExpectFailure(
            [&]
            { systems.RegisterFromFactory<IFileSystem>(&CreateInterface, "EugenixFileSystem003"); },
            "does not provide");
        auto& files = systems.RegisterFromFactory<IFileSystem>(&CreateInterface, FileSystemVersion);
        Check(CreateInterface(FileSystemVersion, &status) == &files &&
                  status == static_cast<int>(InterfaceResult::Ok) &&
                  systems.TryGet<IFileSystem>() == &files,
              "Registry must use the exported interface instance");
        files.Mount(AssetsMount, assets);
        Check(systems.Initialize(), "Could not initialize filesystem");

        const auto path = ResolveFileReference("assets:/Levels/showcase.json", "../data.bin");
        Check(path.generic_string() == "assets:/data.bin", "Relative virtual path lost its mount");
        Check(ResolveFileReference("assets:/root.json", "data.bin").generic_string() ==
                  "assets:/data.bin",
              "Level in mount root lost its mount");
        auto file = files.OpenRead(path);
        const std::array<std::uint8_t, 3> expected{'a', 'b', 'c'};
        Check(file->Size() == expected.size(), "Wrong virtual file size");
        std::array<std::uint8_t, 3> contents{};
        file->ReadExact(std::span(contents).first(1));
        file->ReadExact(std::span(contents).subspan(1));
        Check(contents == expected, "Sequential virtual file reads changed the bytes");
        Check(ReadWholeFile(assets / "data.bin", &files) ==
                  std::vector<std::uint8_t>(expected.begin(), expected.end()),
              "Native path compatibility failed");

        ExpectFailure([&] { (void)files.OpenRead("assets:/../outside.bin"); }, "leaves its mount");
        ExpectFailure([&] { (void)files.OpenRead("unknown:/data.bin"); }, "Unknown file mount");
        ExpectFailure([&] { (void)ReadWholeFile(path, &files, 2); }, "File is too large");
        file.reset();
        const std::array<std::uint8_t, 3> update{'n', 'e', 'w'};
        files.WriteAtomic(path, update);
        Check(ReadWholeFile(path, &files) ==
                  std::vector<std::uint8_t>(update.begin(), update.end()),
              "Mounted save did not replace the file");
        ExpectFailure([&] { files.WriteAtomic("assets:/../outside.bin", update); },
                      "leaves its mount");
        systems.Shutdown();
        ExpectFailure([&] { (void)files.OpenRead(path); }, "Unknown file mount");
        std::cout << "File system tests passed\n";
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
