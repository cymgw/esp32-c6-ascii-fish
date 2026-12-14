import os

Import("env")

core_dir = env.subst("$PROJECT_CORE_DIR")
toolchain_bin = os.path.join(
    core_dir, "packages", "toolchain-riscv32-esp", "bin"
)

if os.path.isdir(toolchain_bin):
    env.PrependENVPath("PATH", toolchain_bin)
