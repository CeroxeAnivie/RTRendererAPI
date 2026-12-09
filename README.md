# RTRendererAPI

**由 Java 驱动的硬件光线追踪渲染库**

保留式场景 / RTXPT 路径追踪 / 原生窗口呈现 / GPU 光照信号

![Java](https://img.shields.io/badge/Java-25%2B-orange?style=flat-square&logo=openjdk&logoColor=white)
![Platform](https://img.shields.io/badge/Platform-Windows%20x64-lightgrey?style=flat-square&logo=windows&logoColor=white)
![GPU](https://img.shields.io/badge/GPU-NVIDIA%20RTX-76B900?style=flat-square&logo=nvidia&logoColor=white)
![Graphics API](https://img.shields.io/badge/Graphics-D3D12%20%2F%20DXR-0078D4?style=flat-square)
![Build](https://img.shields.io/badge/Build-Gradle-02303A?style=flat-square&logo=gradle&logoColor=white)
[![License](https://img.shields.io/badge/License-Apache_2.0-blue.svg?style=flat-square)](LICENSE)

---

RTRendererAPI 8.0.0 让 Java 应用把保留式场景交给 NVIDIA RTXPT。桌面应用可以直接呈现路径追踪画面；已有渲染器也可以接收 GPU 光照信号并自行合成。

**适用场景**：Java 桌面渲染器、实时 RTX 预览、现有渲染管线的 GPU 光照集成。

### ✨ 核心能力

- **保留式场景**：网格、材质、实例和光源按事务提交，相机与画面参数按帧更新。
- **完整路径追踪**：RTXPT 原生窗口呈现；DLSS、帧生成和 Reflex 等能力按会话请求并由运行时探测。
- **介质传输**：支持折射、RGB 吸收和嵌套介质。
- **独立光照**：通过共享 GPU 资源和 fence 交接光照信号，宿主按 GPU 完成时间归还租约，无需 CPU 回读。
- **预编译运行时**：后端 JAR 自带 Windows 运行时，消费方无需安装 RTXPT SDK 或 shader 编译器。

### 🧩 支持范围

| 项目 | 8.0.0 |
| --- | --- |
| Java | Java 25 或更高版本 |
| 平台 | Windows x86_64 |
| GPU | 支持硬件光线追踪的 NVIDIA RTX GPU |
| 图形 API | Direct3D 12 与 DXR |

## 🚀 快速开始

发布到 Maven Central 后，依赖 `renderer-rtxpt` 即可；它会带入同版本的 `renderer-api`。

**Maven**

```xml
<dependency>
    <groupId>top.ceroxe.rt</groupId>
    <artifactId>renderer-rtxpt</artifactId>
    <version>8.0.0</version>
</dependency>
```

**Gradle Kotlin DSL**

```kotlin
repositories {
    mavenCentral()
}

dependencies {
    implementation("top.ceroxe.rt:renderer-rtxpt:8.0.0")
}
```

运行[原生场景示例](examples/native-scenes/README.md)，可以看到从创建会话、提交场景到更新帧并正确关闭的完整流程。需要自行合成画面的应用可按[有限光照指南](docs/Java.md#输出与生命周期)接入。

## 🛠️ 构建与验证

在 Java 25 下运行 CPU 检查。构建通过仓库工具限制进程树内存为 10 GiB：

```powershell
$pwsh = (Get-Command pwsh -ErrorAction Stop).Source
.\tools\Invoke-BoundedBuild.ps1 `
  -FilePath $pwsh `
  -ArgumentList @('-NoProfile', '-Command', '& .\gradlew.bat check --no-daemon --no-parallel --max-workers=1') `
  -MemoryLimitGB 10
```

仓库开发和发布前的本地验证可将两个模块安装到 Maven Local。先按[源码构建说明](tools/README.md)准备锁定的 RTXPT 源码和 Windows 工具链，再运行：

```powershell
$pwsh = (Get-Command pwsh -ErrorAction Stop).Source
.\tools\Invoke-BoundedBuild.ps1 `
  -FilePath $pwsh `
  -ArgumentList @('-NoProfile', '-Command', '& .\gradlew.bat publishToMavenLocal --no-daemon --no-parallel --max-workers=1') `
  -MemoryLimitGB 10
```

该命令把 `8.0.0` 安装到本机 Maven 仓库，不会发布到 Maven Central。消费者发布后使用上面的 Maven Central 配置即可。

## 📚 文档

- [Java 接入](docs/Java.md)：场景、帧、配置和输出生命周期。
- [API 参考](docs/Java-API-Reference.md)：公开类型与源码。
- [运行时与 JVM 宿主](docs/runtime-distribution.md)：启动宿主和运行时打包。
- [诊断接口](docs/rtxpt-diagnostics.md)：运行状态、执行证据和采集控制。
- [兼容性与升级](docs/COMPATIBILITY.md)：8.0.0 的破坏性变更和迁移方式。

## 🔐 许可证

适配代码采用 [Apache-2.0](LICENSE)。上游组件遵守各自许可证，见[第三方声明](THIRD_PARTY_NOTICES.md)。漏洞报告方式见[安全策略](SECURITY.md)。
