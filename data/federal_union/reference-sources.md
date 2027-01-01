# 现实行政区划参考

各辖区的 `profile.csv` 记录参考驻地、现实区划口径和来源。`reference_districts.csv` 记录可在区划树中浏览的单位。行政单位、统计区和地理位置分别标注。模拟人口仍使用原项目的数据口径。

- 地图采用 Wikimedia Commons 的《Blank Map World Secondary Political Divisions》。保留原图的 Robinson 投影、路径坐标、变换和分组。C 驱动直接读取 SVG，展开嵌套变换，处理贝塞尔曲线和圆弧，按陆地、国家轮廓、下级行政线和选区分层绘制。 [Wikimedia Commons 原图与 CC0 许可](https://commons.wikimedia.org/wiki/File:Blank_Map_World_Secondary_Political_Divisions.svg)
- SVG 中的 `metadata#constitution-district-hierarchy` 按联邦、加盟州、直辖区、海外属地和下级区划嵌套保存宪法区划 ID。对应地理路径以 `data-map-areas` 标注归属，以 `data-map-district` 映射单个区划，以 `data-map-reference` 标注参考范围。没有对应边界的条目仍可在区划树中查看。
- 波兰–立陶宛大区按第 VI.vi 款登记六个广域市和十二省。柯尼斯堡广域市使用原 SVG 的加里宁格勒州轮廓作定位参考，市界待录。奥匈–多瑙河大区按第 VI.v 款登记君士坦丁堡广域市和上奥地利省。君士坦丁堡广域市的地图设定范围沿博斯普鲁斯海峡、马尔马拉海和达达尼尔海峡划分，采用伊斯坦布尔欧洲一侧、埃迪尔内、克尔克拉雷利、泰基尔达及加里波利半岛的源图轮廓。博斯普鲁斯海峡两岸参照标注分开，海峡绘作水域。上奥地利省采用源图中的上奥地利州轮廓。编号区划和原图未表示的岛屿或市镇仅保留行政归属。
- 法属圭亚那、瓜德罗普、马提尼克、留尼汪和马约特的资料卡采用法国政府 API 的市镇名称及 INSEE 代码。 [法国行政区划 API](https://geo.api.gouv.fr/decoupage-administratif/communes)
- 马耳他六个地方大区及 68 个地方议会的归属采用地址登记机关名册。 [马耳他地方议会名册](https://address.gov.mt/local-council/)
- 冰岛自治市名称及轮廓采用冰岛自然科学研究所（Náttúrufræðistofnun / LMÍ）的 IS 50V 行政区划数据（2024 年 6 月 26 日版）。 [IS 50V 数据](https://www.natt.is/en/resources/geospatial-data/base-map-data) · [CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)
- 罗马市的 15 个市政区来自 Roma Capitale 的统计年鉴，挂在理想国罗马广域市的地理参考下。联邦罗马专区依据宪法第 20、34 条，在罗马市中心设定一个独立的可点击示意面。具体地籍界线待定。 [罗马市统计年鉴](https://www.comune.roma.it/web-resources/cms/documents/01_Territorio_Annuario_2025.pdf)
