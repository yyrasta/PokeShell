// SPDX-License-Identifier: MIT
// Lock screen = a separate short-lived process (`pokeshell lock`): ext-session-lock-v1 + PAM. If the daemon crashes the
// lock survives; if THIS process crashes the compositor keeps the session locked (that is the protocol's guarantee).
#pragma once
#include "core/config.hpp"

namespace ps {
int lock_main(const Paths& paths);
// Pure helper for tests: what a password field of n typed characters renders as.
int lock_dot_count(size_t n);
}  // namespace ps
