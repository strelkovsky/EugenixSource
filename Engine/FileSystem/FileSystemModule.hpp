#pragma once
#include "IFileSystem.hpp"

#if defined(_WIN32)
#if defined(EUGENIX_FILESYSTEM_BUILD)
#define EUGENIX_FILESYSTEM_API __declspec(dllexport)
#else
#define EUGENIX_FILESYSTEM_API __declspec(dllimport)
#endif
#else
#define EUGENIX_FILESYSTEM_API __attribute__((visibility("default")))
#endif

namespace Eugenix
{
    extern "C" EUGENIX_FILESYSTEM_API void* CreateInterface(const char* name,
                                                            int* returnCode) noexcept;
} // namespace Eugenix

#undef EUGENIX_FILESYSTEM_API
