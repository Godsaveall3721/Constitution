# F.U. 联邦同盟及加盟州视觉规范（欧陆制度纹章与旗帜体系）

本 README 汇总了此前关于 **T.R.（理想国州 / 联邦同盟）** 徽章与旗帜“去美式化、欧陆制度化”的设计演变、纹章盾形规范、可复用提示词模板、旗帜印制/数字规范以及机构/旗帜礼仪规则。

---

## 一、风格演变与对比

| 维度 | 美式新古典铸币浮雕风（原版参考） | 欧陆制度纹章扁平化（目标体系） |
| :--- | :--- | :--- |
| **核心定位** | Neoclassical Medallion / Relief Seal | European Institutional Heraldic Flat Vector |
| **材质与光影** | 高光金属、强阴影、斜面浮雕、宝石点缀 | 统一深色描边、精细线刻、二维平涂/轻量分层 |
| **外框结构** | 圆形奖章/印章外框 | 纹章盾（Escutcheon）、建筑门楣框、绳纹内边 |
| **色彩克制度** | 偏亮金与戏剧化对比，易显厚重或“游戏/AI 徽章味” | 深藏青、做旧金、冷石灰、暗红/深蓝飘带、米白底 |
| **适用场景** | 纪念币、局部装饰 | 公文抬头、机构 VI、典礼/日常旗帜、层级区分 |

**核心改造秘诀**：保线条密度、砍 3D 浮雕、换盾形框架、锁低饱和配色。

---

## 二、非美式盾形（Escutcheon）参考

欧洲国家机构与传统纹章更偏好几何感更强、线条更克制的盾形，而非美式常见的顶部波浪折角盾：

1. **半圆底盾（Round-base / German-style Escutcheon）**：顶部平直、两侧垂直、底部饱满半圆。稳重、现代、法理与工业感强。
2. **熨斗盾（Heater Shield）**：顶部平直、两侧微扩或平行、底部平滑收钝尖。经典西欧/中世纪正统纹章感。
3. **马头盾 / 椭圆形盾（Testa di Cavallo / Oval Cartouche）**：带波浪收腰或对称蛋形/椭圆。古典、罗马/地中海法统感更浓。
4. **法式现代盾（Modern French / Samnite Shield）**：接近圆角长方形，底边正中微尖。版面利用率高，适合承载法典与复杂符号。

---

## 三、标准色板与印刷/数字资产规范

### 1. 基准色板（建议锁死）

| 用途 | 名称 | 参考 Hex | 备注 |
| :--- | :--- | :--- | :--- |
| 主底色 | 深藏青（Deep Navy） | `#162B54` | 盾底与旗面主色，避免纯黑或荧光蓝 |
| 主纹章色 | 做旧金（Muted Antique Gold） | `#C7A24B` | 替代高光亮金；植物枝叶需与徽章本体色相统一 |
| 辅色/金属灰 | 冷石灰（Cool Stone Gray） | `#8E969E` | 徽章/法典/铭文辅件与银灰纹饰 |
| 强调色 | 暗红（Crimson） | `#7A242B` | 飘带点缀、联邦总统旗厚重边框带 |
| 底色/流苏 | 米白 / 浅象牙（Off-White / Ivory） | `#F4F2EC` | 旗外衬底、浅色流苏与卷轴底色 |

### 2. 非实体打印版（Flat Print / Vector-Ready）规范

在输出用于印刷、排版或矢量化描摹的**非物理实体版**时，必须与“礼宾布料渲染版”明确区分：

- **去物理感**：彻底移除布料褶皱、织物经纬、风吹光影、环境投影与相机景深；旗面底色保持纯平色块填充。
- **流苏与边框扁平化**：流苏统一为浅米白/象牙色（避免因压暗而发灰发脏），典礼边饰改用二维图形化线条或角花表达，不叠加立体毛刺。
- **安全边距与越界控制**：正方形旗面（1:1）内，主徽（含冠饰、外围枝叶与底部飘带）须完整收进内框安全区，严禁越界触碰或压盖边框。
- **导出格式**：优先输出 **PNG**（透明底用于徽章/简徽，纯米白底用于完整旗帜）；如需进印厂或 AI 矢量化，建议保留高分辨率底图并另存 SVG/PDF 矢量稿。

---

## 四、可复用提示词体系

### 1. 通用风格母版（英文）

```text
Flat European institutional heraldic emblem, refined 2D vector official seal on an off-white background. Crisp uniform dark outlines with intricate engraved linework, flat cel shading instead of 3D metallic relief. Framed in a classic European heraldic escutcheon shield (flat top, straight sides, rounded-pointed bottom) with a rope-twist inner border, surrounded by a symmetrical flat antique gold laurel wreath. Restrained official color palette: deep navy blue shield field, muted antique gold, cool stone gray, crimson/blue ribbon accents. No photorealistic bevels, no drop shadows, no 3D coin medallion look.
