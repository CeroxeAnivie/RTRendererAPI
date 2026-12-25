# 贡献指南

## 提交 Pull Request 前

使用 JDK 25、仓库内 Gradle Wrapper 构建 Java 25 公共 ABI。一次改动应保持在一个明确的
ownership boundary 内；不得通过更新 ABI baseline 掩盖尚未解释的二进制差异。

```console
python tools/invoke_bounded_build.py --file-path ./gradlew.bat --argument-list clean check assemble --dependency-verification=strict --no-daemon --no-parallel --max-workers=1 --console=plain
```

native RTX 验收需要文档规定的 SDK 根目录和可信 Windows RTX runner。来自 fork 的 Pull Request 不得在
self-hosted GPU runner 上执行；该门禁仅由 merge queue 或维护者拥有的分支触发。

## 公共 API 变更

- 遵守 `docs/COMPATIBILITY.md` 中的兼容级别与版本策略。
- 在当前 major 内需要二进制兼容时，优先通过 builder、新类型或 interface default method 增加公共能力。
- 为改动覆盖的空输入、非法输入、并发、取消和清理路径补充 contract test。
- 只有审查过当前 major 的公共二进制差分后，才能更新版本化 ABI baseline。
- 没有类型化 execution evidence 时，不得把实现描述为 active。

## 验证发布消费者

独立 Gradle 工程只通过 Maven POM 解析两个模块，检查 RTXPT 服务提供者、运行时 SHA-256 和预编译布局。它使用应用自己的 JVM 调用 `RtxptRuntime.binDirectory()`，不初始化 GPU。发行包不应包含开发宿主、编译工具或着色器源码。

先按[源码构建说明](tools/README.md)准备锁定的 RTXPT 运行时，再从仓库根目录发布到隔离的暂存仓库：

```console
python tools/verify_published_consumer.py
```

脚本读取 `gradle.properties` 中的 `project_version`，暂存成功后才运行消费检查。如只复核已有制品，追加 `--repository "<Maven 仓库目录>"` 跳过暂存；依赖已缓存时可加 `--offline`。发布验收仍使用本次构建的暂存仓库。

通过时，消费者输出 `PUBLISHED_RUNTIME PASS`。该检查不替代 RTX 硬件验收。

## Pull Request 内容

说明根因、行为契约、失败/回滚行为与已执行验证。不得提交生成文件、本地 SDK 路径、凭据、下载工具或构建输出。
安全敏感问题遵循 `SECURITY.md`，不进入公开 review 流程。

## 发布流程

当前源码版本为 `8.0.0`，正式 Maven Central 坐标已写入 README；但截至本说明更新时，Central 尚未提供 `renderer-rtxpt-adapter:8.0.0`。本地构建只发布到 Maven Local 或仓库内 staging。发布到 Central 的账号、签名和上传凭据属于发布环境配置，不能通过本地 staging 结果推断远端发布状态。

每次正式发布前：

1. 选择 SemVer 版本并同步 `gradle.properties`、README、兼容性说明和发布制品坐标。
2. 通过确定性检查、当前 major ABI 验证、独立 published-consumer 检查及适用的有界 RTX 验收。
3. 用当前源码构建并检查两个模块的 POM、JAR、sources/Javadoc JAR、依赖闭包、运行时 SHA-256 和发行许可证。
4. 确认正式仓库的发布、签名、凭据和回滚流程后，再发布至 Maven Central；本地 staging 不代替此步骤。
5. 对已发布制品执行外部解析验证，核对发布校验和，然后创建对应的 annotated `vMAJOR.MINOR.PATCH` 源码 tag。
