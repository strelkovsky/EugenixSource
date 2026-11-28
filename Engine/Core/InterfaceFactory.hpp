#pragma once

namespace Eugenix
{
    // Имя содержит версию интерфейса. Модуль владеет возвращаемым объектом.
    using CreateInterfaceFn = void* (*)(const char* name, int* returnCode);

    enum class InterfaceResult : int
    {
        Ok = 0,
        Unsupported = 1
    };
} // namespace Eugenix
