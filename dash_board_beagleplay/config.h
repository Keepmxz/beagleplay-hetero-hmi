#ifndef CONFIG_H
#define CONFIG_H

// 龙图腾设置
constexpr int DRAGON_RPM_THRESHOLD = 15000;    // 触发龙图腾的转速阈值
constexpr double DRAGON_SIZE_RATIO = 1.2;     // 龙图腾相对于仪表盘的比例 (0.75 = 75%)
constexpr double DRAGON_SCALE_MIN = 0.95;      // 龙图腾最小缩放
constexpr double DRAGON_SCALE_MAX = 1.05;      // 龙图腾最大缩放
constexpr int DRAGON_IMAGE_MAX_SIZE = 1024;     // 龙图腾图片最大尺寸

// 粒子系统设置
constexpr double PARTICLE_SPEED_MIN = 1.0;     // 粒子最小速度
constexpr double PARTICLE_SPEED_MAX = 3.0;     // 粒子最大速度
constexpr double PARTICLE_SIZE_MIN = 2.0;      // 粒子最小尺寸
constexpr double PARTICLE_SIZE_MAX = 3.0;      // 粒子最大尺寸
constexpr int PARTICLE_MAX_COUNT = 50;         // 最大粒子数量
constexpr int PARTICLE_LIFE_MIN = 20;          // 粒子最小生命周期
constexpr int PARTICLE_LIFE_MAX = 50;          // 粒子最大生命周期

// 雨滴设置
constexpr double RAINDROP_SPEED_MIN = 2.0;     // 雨滴最小速度
constexpr double RAINDROP_SPEED_MAX = 7.0;     // 雨滴最大速度
constexpr double RAINDROP_SIZE_MIN = 2.0;      // 雨滴最小尺寸
constexpr double RAINDROP_SIZE_MAX = 6.0;      // 雨滴最大尺寸



// 数据来源选择
// BeaglePlay 当前版本先使用模拟模式。
// 如需切换真实 OBD，请确认 SocketCAN（can0）可用后取消下一行注释。
//#define USE_REAL_OBD

// 模拟模式选择
#define USE_METER_SIMULATION // 使用仪表自身丝滑模拟

#endif // CONFIG_H
