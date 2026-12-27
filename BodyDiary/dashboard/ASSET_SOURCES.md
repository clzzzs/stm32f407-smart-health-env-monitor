# 身体日记 · 素材与数据说明

## 页面图片

- 今日页的 `assets/pulse.webp` 由本次对话用户提供的 1280 × 720 横图压缩而来。手搭手腕的情景只用于生活场景展示。MAX30102 项目实际采用指尖光学测量。
- 记录页的 `assets/window.webp` 来自用户本次提供的 896 × 1120 窗边静物图。该图用于日期区域，画面亮度与实际照度无关。
- 设备页的 `assets/board.webp` 和 `assets/sensor.webp` 分别为原项目 `本次会话图片_01a296c2` 中的 `008_截图_68.jpg` 与 `006_截图_58.jpg` 裁切版。它们仅展示原型局部，不能证明整机已经联网上报。
- 标志、叶枝、天气和界面图标为本版绘制的矢量图。首页不再引用旧版手环素材。页面没有依赖外部图床、统计脚本或在线字体。
- 网页设计参考仅用于研究结构和配色。两张场景图的来源授权由提供方保留，正式公开销售前需要核实生成工具的授权以及实物照片使用权。

## 字体

[Geist](https://github.com/google/fonts/tree/main/ofl/geist) 用于数字与西文。[Noto Sans SC](https://github.com/google/fonts/tree/main/ofl/notosanssc) 用于正文，[Noto Serif SC](https://github.com/google/fonts/tree/main/ofl/notoserifsc) 用于中文标题。均为本地 WOFF2 子集，扩展字符使用系统回退。SIL Open Font License 1.1 的原文与版权声明存放在 assets 中的三个 OFL.txt 文件内，分发时请保留。

## 数据

`archive.js` 中的 24 点来自原项目 `wave_report/MAX30102_波形对比报告.html` 表格，日期为 2026 年 12 月 23 日，采样率 25 Hz，时间列从 0.00 s 至 0.92 s。每个通道展示原始、去基线和带通输出。长采集文件 `docs/data.txt` 是另一份四列数据。两者均不作为血氧仪配对记录。

`?demo=1` 或双击页面进入浏览器演示。通过本地服务打开且未指定演示时，仅轮询同目录 `data.json`。网页不直接登录 OneNET。血氧仪对照完全由本机手动录入。
