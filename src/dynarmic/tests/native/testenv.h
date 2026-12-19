// SPDX-FileCopyrightText: Copyright 2025 Eden Emulator Project
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <catch2/catch_test_macros.hpp>
#include <numeric>
#include <bit>

template<typename F>
void CheckedRun(F&& fn) {
    fn();
}
