# 第三方软件声明

本文件概述 `renderer-rtxpt-adapter` 的运行时依赖及随附 RTXPT 二进制所带的上游声明。最终许可证文本以实际选定版本的上游项目、Maven 制品和发行 JAR 为准；本清单用于发布审查，不改变任何第三方许可。

## 运行依赖

`renderer-rtxpt-adapter` 的 Maven 运行依赖由 `renderer-rtxpt-adapter` 发布 POM 和 Gradle dependency lock 定义。当前模块显式声明 fastutil；项目许可证随两个 JAR 发布。不要把仅用于测试、构建工具或 shader 编译的依赖列为运行依赖。

内嵌 RTXPT ZIP 包含上游二进制及其 `ThirdPartyLicenses/`。不同发行物的依赖版本和许可文本可能变化，发布时必须以实际 JAR、运行时清单和随包许可文件逐项核对，不依据开发 classpath 推断。

## 维护规则

仓库保存 RTXPT 版本与来源于 `renderer-rtxpt-adapter/NOTICE-RTXPT.txt`；内嵌运行时 ZIP 保留上游随附的 `ThirdPartyLicenses/`。重新分发前核对实际运行依赖、原生组件和对应版本随附的许可证文本；本说明是核对入口，不能代替实际分发包的许可检查。
