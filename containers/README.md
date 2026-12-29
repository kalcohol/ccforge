# 验证镜像

lane 内容、运行命令、工作树隔离要求与支持范围统一见[测试说明](../docs/testing.md)。同机并行见 [Linux 验证](../docs/linux-verification.md)。

| 目标 | 镜像 | Containerfile |
| --- | --- | --- |
| llvm | forge-llvm | Containerfile.llvm |
| gcc16 / gcc-exec / gcc-exec23 | forge-gcc16 | Containerfile.gcc16 |
| zig | forge-zig | Containerfile.zig |
| tsan | forge-tsan | Containerfile.tsan |
| asan | forge-asan | Containerfile.asan |
| [aarch64 / sve / riscv64 / rvv](../docs/testing.md#aarch64-和-risc-v-数值验证) | forge-numerics | Containerfile.numerics |
| local | 主机工具链 | 无 |
