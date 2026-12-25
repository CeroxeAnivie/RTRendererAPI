# 兼容性与版本

本文适用于 **8.0.0**。当前运行平台为 Java 25、Windows x86_64、D3D12/DXR 与受支持的 NVIDIA GPU。

## 依赖与升级

- 依赖 `renderer-rtxpt-adapter`，由它带入同版本 `renderer-api`。
- 8.0.0 是破坏性升级；不要混用 7.x provider、原生 DLL、私有 shader ABI 或源码 overlay。
- 8.0.0 的 Java provider 与原生桥接需成套更新。当前桥接使用内部 JNI ABI 11，不加载旧 DLL。
- `top.ceroxe.rt.rtxpt.bridge` 已移除。验证本地构建时，通过 `top.ceroxe.rt.rtxpt.runtime` 指定完整运行时目录。
- 旧 `renderer-core`、`renderer-nvidia`、Vulkan 后端、双后端路由和组合器不属于 8.0.0 运行图。
- 按[运行时契约](runtime-distribution.md)从专用 JVM 宿主启动。显式选择的运行时不完整时启动失败，不回退到旧开发目录。

## 公开接口

`Renderer` 保留生命周期、场景事务、帧提交和真实扩展查询。旧 CPU 帧读取、通用 GPU command/resource、GPU 枚举及私有资源池探针不再提供。

`RendererConfig` 包含 frameReconstruction、frameGeneration、lowLatency、denoising、rayTracingOptimizations、pathTracing 和 resources。geometryBytes、textureBytes、totalAssetBytes 是资产准入限制，不是显存驻留统计。

质量参数以 `PathTracingQualityOptions` 当前公开字段为准。旧 exactOpticalInterfaces、SCENE_ANALYTIC、pointLimit、directionalStrata 和自定义 SHaRC 容量/训练参数不再提供；原生 SHaRC 启停保留。

NativeLighting、Sparse 和共享同步作为外部桥接能力提供，不等同于 RTXPT 原生光照算法。共享输出须核对 sequence、scene revision、attribute generation、clock、格式与尺寸，并按 GPU completion 归还租约。

`NativeLightingPublication` 统一使用六参数构造器。从五参数调用迁移时，在末尾传入 `null`，继续沿用已发布的宿主光照响应表。

有限光照的 DLSS Ray Reconstruction 通过 `NativeLightingControl.lightingReconstruction(DLSS_RR)` 显式选择；先用 `openNativeLighting(...)` 建立会话，再在首帧前设置。不再提供 `openReconstructedNativeLighting(...)` 快捷入口。

`SparseLightSource` 的自定义构造统一使用完整参数。点光源仍可通过 `SparseLightSource.point(...)` 创建。迁移省略可见性半径的旧调用时，传 `-1` 沿用发光体自身尺寸。省略可见性、衰减和层的旧调用分别补 `NEAREST_POINT`、`INVERSE_SQUARE_FINITE` 和 `STATIC`。

网格定义与实例成员资格分别管理。移除最后一个实例不会删除仍声明的网格；再次使用相同定义可复用已导入输入。调用方应在资源真正淘汰时发送 `removeMesh`，或通过场景 reset 释放定义。原生层保留全部活跃语义变体，每个已声明网格最多额外保留一个休眠变体；休眠实例不进入追踪图。休眠期间的几何修改在再次激活时上传并构建，不能继续使用旧几何。此生命周期不等同于显存预算或 FPS 保证。

## 能力边界

5.0.0 的输入尚未全量对齐。有限光照已接通实例角色、帧雾、packedLight 回退、临时几何显式上一姿态，以及宿主覆盖率重建信号；这些能力不代表普通 beauty 路径具备同样语义。

自定义 shaderData、旧帧 lightmap、帧级多重采样／纹理 footprint、DepthProjectionState、InstanceRenderState、surface overlay 和非物理材质模型已从接口删除。空间缩放、adaptive MFG、RTXMU 配置与未实现的 fallback 旋钮同样删除。非闭合介质仍拒绝。普通 beauty 还不支持精确投影、帧雾、自定义实例角色与最近邻／clamp 纹理策略。beauty 的顶点颜色、网格 UV2、packedLight、临时几何显式上一姿态尚未接通，调用方不能依赖这些输入产生效果。

FG 请求、原生激活状态和实际呈现帧数是不同信息。资产预算、CPU 墙钟和 GPU 查询耗时也不能相互替代。

光学场景支持折射、透射、吸收与嵌套介质；没有公开接通的体散射参数不属于本版接口保证。

实际签名见[API 参考入口](Java-API-Reference.md)，调用方式见[Java 指南](Java.md)。

## Rebased backend and removed contracts

The immutable retained-scene data and direct-buffer ownership start from the 5.0.0
baseline. The active rendering backend is RTXPT 1.9.0 through the external JNI bridge.
Primary CPU scene resources use primitive-key hash storage and per-publication change
journals. Native completion explicitly retires old resource values; stable frames do
not scan those tables. Failed transaction branches remain isolated.

This is a breaking release. Generic graphics/compute/RT command submission, arbitrary
scene shaders, CPU-frame polling, explicit GPU selection, per-frame shader data, and
photon-map caustic controls are removed from the public API. They are not compatibility
stubs or advertised backend capabilities. Lighting output is available only through
its explicit GPU lease contract; path-traced beauty uses renderer-owned presentation.

The source migration and CPU-locality checks do not establish 5.0.0 FPS equivalence.
Use a complete-request, same-input hardware comparison for performance acceptance.

严格官方会话可显式通过 `RtxptRenderers.openOfficial` / `openOfficialHiddenWindow` 创建；它不暴露 NativeLighting/Sparse 扩展，并拒绝 ANALYTIC_DIRECT 和官方无对应能力的非零逐灯关闭阴影请求。原有扩展入口仍需显式选择，弹球默认不被静默替换。新执行观测方法与 DLL 使用同一桥接 ABI，必须一起部署；不要单独替换 DLL。详见[官方渲染与扩展边界](official-rendering.md)。

解析 beauty 保留正式显式入口 `openAnalytic` / `openAnalyticHiddenWindow` 及配置工厂 `analyticConfiguration()`，与严格官方入口并存。它接受兼容的 ANALYTIC_DIRECT 配置，不强制消费方转用官方输运。模式在创建 renderer 时选定。
