# 运行时与 JVM 宿主

本文适用于 **8.0.0**，说明发布运行时布局、开发运行时和可选 JVM 宿主。不要混用不同版本的 JAR、native DLL 或 shader ABI。

## 两模块运行图

应用依赖 `renderer-rtxpt-adapter`，它会带入同版本 `renderer-api`。只使用公开类型和接口的库可以单独依赖 `renderer-api`，由最终运行的应用选择并提供后端。

目标坐标：

    top.ceroxe.rt:renderer-rtxpt-adapter:8.0.0

当前平台是 Windows x86_64、Java 25、D3D12/DXR 与受支持的 NVIDIA GPU。普通 CPU 帧、旧 Vulkan presenter 和旧 RTXPT／Vulkan 组合器不是本版 provider 的输出承诺。

原生光照会话不需要 Streamline 时，默认按系统高性能顺序选择满足 D3D12 要求的硬件显卡；旧系统按专用显存选择。显式指定显卡仍优先，启用 Streamline 的会话继续使用其原版选卡流程。

## 官方布局

锁定上游为 RTXPT v1.9.0，commit 303b408ab81790a5051abd7573830b7a4112eb8e。官方二进制包 SHA-256 为 d03749c06c4b89befebf1a8938ed88a4aca714ef1053649a6c32f4e7947380dc。

Maven JAR 内的 player runtime ZIP 保留以下相对关系：

    bin/
      rtrenderer_rtxpt.dll
      D3D12/
      ShaderPrecompiled/
      AdapterShaders/
      PrecompiledShaders/
        blobs/
        index.tsv
        globals.txt
        player-v1
    Assets/

player 包不带 JVM 启动器、DXC、shader 源码或源文件清单。自有 bridge 和 AdapterShaders 独立放置；AdapterShaders 不是向上游 ShaderDynamic/Source 注入的文件。`player-v1` 让锁定的上游路径直接使用已打包的 DXIL，不走源码检查或编译器初始化。运行时按命令清单把所需二进制装入运行目录下的 `ShaderDynamic/Bin/dxil`，不用随包附带该缓存。

默认核心包只携带运行时所需的 Fonts、loading_splash.png、许可说明，以及物理天空使用的 5 张固定查找表／云层／噪声贴图；不携带官方示例模型、示例场景、示例材质覆盖文件、大型 HDR 环境示例或 SampleGame。StandaloneTextures 仅允许这 5 个明确文件，不通配收录。Assets/Materials 中的预置覆盖随可选示例包提供；没有覆盖文件时，官方 MaterialsBaker 从实际场景材质导入，不依赖该目录。消费者自己的网格、纹理和环境仍由公开 API 提供，预编译着色器、降噪、DLSS 和画质功能保持完整。构建会检查核心包内容，禁止示例资产重新混入。
原版初始化会枚举 EnvironmentMaps，因此核心包保留该空目录。源码构建树仍保存 ShaderDynamic/Source、DXC 和 `sources.tsv`，构建期用它们生成并校验预编译目录；这些开发输入不会进入 Maven JAR。发行包不包含运行时源码编译回退。

嵌入 Minecraft 等消费者时，当前进程 EXE 是 Java，而不是 RTXPT runtime。API 会话将 runtime bin 以 UTF-8 临时传给上游资源定位入口；构建通过哈希锁定的单点生成变体提供此入口，官方导出文件保持原样。变量仅在原生会话期间设置并于关闭时恢复；查找只发生在初始化和资源路径解析，不在渲染帧循环中，也不增加 runtime 文件。

需要运行官方示例时，显式执行 `:renderer-rtxpt-adapter:packageRtxptExampleAssets`，将生成的 `renderer-rtxpt-adapter/build/example-package/rtxpt-example-assets.zip` 解压到外部运行时根目录，使其 Assets 与 bin 同级；再通过 `top.ceroxe.rt.rtxpt.runtime` 指向该外部 bin。此可选任务不属于默认 jar 或 Maven 发布依赖。

运行时不调用源码编译器。`PrecompiledShaders` 包含构建期二进制、真实命令模板和配置摘要；DXIL 在构建时剥离调试路径。发行包只含运行时会用到的二进制 blob，不含 source checksum 清单、ShaderMake 签名缓存、开发工具或机器运行产生的 shader 缓存。首次加载会校验 blob 摘要，并按原版公开哈希函数重建安装路径对应的缓存键。源码与预编译二进制的匹配在构建期验证。

专用宿主和 native 会话启用 Windows `ProcessChildProcessPolicy.NoChildProcessCreation`，由操作系统禁止 DXC 等子进程启动。该进程也不能启动其它子进程；需要外部程序的消费方须在渲染进程之外启动它们。此策略没有修改或拦截上游代码、没有伪造编译成功，也不依赖环境开关。驱动加载二进制／创建 GPU pipeline 和 JVM 自身 JIT 不是离线 HLSL/native 源码编译。

预编译覆盖以运行时随附清单为准。未收录的配置明确失败，不降低画质或回退运行时编译；扩充组合须在构建期更新清单并重新分发。

### 嵌入式世界输出

原生光照的外部呈现会话可查询 `RtxptWorldAccess`。先更新同一受管场景、设置光照计划（不使用宿主重建），再提交带精确投影的请求及本帧 `View`。世界显示尺寸独立于光照格；`View` 的矩阵为列主序、Y 向上、反向 [0,1] 深度，输入是相对所给原点的坐标。返回为空时应保留当帧的宿主备用绘制，不应使用前一帧的世界颜色或深度。

成功后租约借出同一设备上的两个 D3D12 纹理和共享 fence：预乘线性 `RGBA16_FLOAT`，以及反向设备深度 `R32_FLOAT`（无世界表面为 0）。消费者在同一适配器上等待 ready 值，再提交读取，读取后以同一 fence 发出 completion 值并刷新提交，通知租约后关闭。未发出任何外部 GPU 读取的租约可直接关闭。宿主不负责关闭借出的 Win32 句柄；退出前必须退还租约并使已导入的 GPU 消费退休。天空、背景、后处理和 UI 可仍由宿主绘制。统一世界入口不读取宿主产生的接收面、不发布中间光照信号。

此入口要求桥接 JNI ABI 14 和随之构建的 DXIL（`RtrWorldVisibilityVS`、`RtrWorldVisibilityPS`、`RtrWorldLayersPS`、`RtrWorldLighting`、`RtrWorldShading`、`RtrWorldFluxDeposit`、`RtrWorldFluxResolve`）；不能用原有同版本的 Maven Local 缓存替代同批产物。

JAR 中的 player runtime ZIP 与 SHA-256 位于 `META-INF/native/windows-x86_64`。`RtxptRuntime.binDirectory()` 校验并返回 `bin`，不创建设备。提取过程校验摘要，在进程间加锁，并在完整校验后替换缓存。player JAR 不带 `rtrenderer_jvm_host.exe`，因此 `RtxptRuntime.jvmHostExecutable()` 会报告开发宿主不可用。直接运行源码编译得到的类时，可用 `-Dtop.ceroxe.rt.rtxpt.runtime=<运行时 bin 的绝对路径>` 指定本机开发运行时；该目录应包含宿主、DXC、shader 源码和 `sources.tsv`。

D3D12 compute PSO 缓存在 runtime cache root 下独立写入 `D3D12PipelineCache/pipeline-library.bin`。默认使用 `%LOCALAPPDATA%/RTRendererAPI/RTXPT`（没有 `LOCALAPPDATA` 时使用 JVM 临时目录）；`top.ceroxe.rt.rtxpt.cache` 可替换默认路径的父目录，显式传入 cache root 则直接使用该目录。即使开发者显式指定 runtime bin，PSO 缓存也不写到 bin 或 runtime 版本目录。每个 cache root 只保留一个不超过 64 MiB 的 GPU pipeline library；文件带格式、GPU 身份和 SHA-256 校验，D3D12 驱动还会验证兼容性。缓存损坏、不兼容或不可写时，本次渲染仍可创建 PSO，只会失去相应的启动加速。首次冷启动仍需驱动生成 PSO；缓存建立后的同机启动才可复用。

## 开发 JVM 宿主启动契约

Maven player runtime 面向已由自身 Java launcher 启动的应用，不需要专用 EXE。源码构建与仓库示例可以使用本机开发运行时里的 `rtrenderer_jvm_host.exe`；嵌入式 API 会话通过构建侧 runtime-root 入口向上游提供资源目录。宿主使用公开 JNI_CreateJavaVM，不 hook CRT、不依赖 Java launcher 私有接口或 IPC 服务。

以下环境字段只用于本机开发宿主启动消费方示例，不属于 Maven player 包的启动接口：

只在子进程环境中设置：

| 字段 | 含义 |
| --- | --- |
| RTR_JVM_DLL | 绝对 jvm.dll 路径 |
| RTR_JVM_CLASSPATH | 完整 Java classpath |
| RTR_JVM_MAIN | Java binary class 名称 |
| RTR_JVM_OPTION_COUNT | VM 选项数，省略表示 0 |
| RTR_JVM_OPTION_0…N-1 | 每个字段保存一个完整 VM 选项 |
| RTR_JVM_ARG_COUNT | Java main 参数数，省略表示 0 |
| RTR_JVM_ARG_0…N-1 | 每个字段保存一个完整 main 参数，可为空 |

参数按字段传递，不再经过一套引号／分隔符解析。数量上限为 4096；classpath 单独传入，不在 VM 选项中重复设置 -Djava.class.path。中文类名、路径、参数与 VM 属性由 Unicode 入口处理。

**宿主没有 --jvm、--classpath、--main 启动旗标。**真实 process argv 归原版 RTXPT 解析，应用 Java 参数走 RTR_JVM_ARG_*。宿主调用 main 后由标准 DestroyJavaVM 等待非 daemon 线程；异常、参数错误及 VM 创建失败返回明确退出码。

原生 nonInteractive 属于 process argv／原生配置，不是 Java main 参数。原生错误可能终止整个宿主进程；外层应保留真实日志和非零退出码，不假定所有失败都能作为 JNI 异常捕获。

源码构建与 SDK 配置见[工具说明](../tools/README.md)，场景参数见[原生场景示例](../examples/native-scenes/README.md)。
