// SPDX-FileCopyrightText: Copyright 2026 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

/* This file is part of the dynarmic project.
 * Copyright (c) 2020 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#pragma once

#include <functional>
#include <memory>
#include <optional>

#include "common/common_types.h"

#if defined(ARCHITECTURE_arm64)
namespace oaknut {
class CodeBlock;
}  // namespace oaknut
#else
#    error "Invalid architecture"
#endif

namespace Dynarmic::Backend {

#if defined(ARCHITECTURE_arm64)
struct FakeCall {
    u64 call_pc;
};
#else
#    error "Invalid architecture"
#endif

class ExceptionHandler final {
public:
    ExceptionHandler();
    ~ExceptionHandler();

#if defined(ARCHITECTURE_arm64)
    void Register(oaknut::CodeBlock& mem, std::size_t mem_size);
#else
#    error "Invalid architecture"
#endif

    bool SupportsFastmem() const noexcept;
    void SetFastmemCallback(std::function<FakeCall(u64)> cb);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}  // namespace Dynarmic::Backend
