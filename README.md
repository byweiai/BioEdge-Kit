# BioEdge-Kit v1.0 (Anonymous Review Artifact)

面向智慧康养穿戴终端的开源轻量化跌倒感知参考核与 TAF 四维合规自测套件（MIT License）。

## 目录结构
- `firmware/bioedge_w8a32.h`：单头文件零堆纯 C99 参考核（一阶能量门控、静态刚体 SO(3) 不变重力解耦、W8A32 权重量化标量卷积/线性算子、三层或门控生理静息复核；对应 `25Hz_3Axis_INT8` 4.94 KB Flash 常量与 0 B 动态堆分配）。
- `firmware/test_bioedge_c99.c`：零警告 C99 单元测试（验证能量门控、5 组三维 SO(3) 旋转漂移 `< 1e-4`、W8A32 算子精确算术与三层或门控逻辑）。
- `profiles/taf_4d_baseline.json`：对接电信终端产业协会（TAF）标准的机器可读四维起步测评基线与三级部署矩阵配置。
- `profiles/sample_bioedge_v54_report.json`：`BioEdge-Fall (25Hz_3Axis_INT8)` 与物理 ESP32-C3 实测参考遥测样例。
- `bench/taf_auditor.py` & `bench/test_taf_auditor.py`：零第三方依赖 Python 3 合规自测命令行工具与单元测试。

## 一键复现与自测
```bash
make test
```

或分步执行：
```bash
gcc -std=c99 -O2 -Wall -Wextra -Werror firmware/test_bioedge_c99.c -lm -o test_bioedge_c99 && ./test_bioedge_c99
PYTHONPATH=bench python3 -m unittest discover -s bench -p "test_*.py" -v
python3 bench/taf_auditor.py --telemetry profiles/sample_bioedge_v54_report.json
```
