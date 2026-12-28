-- r2：官方 2026-12-25 配置包把测试技能组（40002-40013）与 40001 的 side_effect 链
-- 预置到无模板文本的新 id（2640-2652，effect_info.info 为空），属镜像超前/掏空而非
-- 玩家可见数据变化；主干 29 个场景以这组为稳定效果载体（2528-2533/2152/2153/2201-2203/43）。
-- 按 2026-11-20 基线还原链、参数、威力与 PP。证据：新旧双库 diff + effect_info 2640+ 空文案现查。

UPDATE moves SET side_effect='[43]', side_effect_arg='[2]', power=0, max_pp=5 WHERE id=40001;
UPDATE moves SET side_effect='[2528]', side_effect_arg='[1, 100]', power=85, max_pp=5 WHERE id=40003;
UPDATE moves SET side_effect='[2529]', side_effect_arg='[3, 1]', power=85, max_pp=5 WHERE id=40004;
UPDATE moves SET side_effect='[2530]', side_effect_arg='[100, 0]', power=85, max_pp=5 WHERE id=40005;
UPDATE moves SET side_effect='[2532]', side_effect_arg='[1, 1, 50]', power=0, max_pp=5 WHERE id=40006;
UPDATE moves SET side_effect='[2533]', side_effect_arg='[100, 0, 2]', power=120, max_pp=5 WHERE id=40007;
UPDATE moves SET side_effect='[2471]', side_effect_arg='[100, 41, 41]', power=120, max_pp=5 WHERE id=40008;
UPDATE moves SET side_effect='[2201]', side_effect_arg='[60]', power=1, max_pp=20 WHERE id=40009;
UPDATE moves SET side_effect='[2202]', side_effect_arg='[4]', power=1, max_pp=5 WHERE id=40010;
UPDATE moves SET side_effect='[2203]', side_effect_arg='[]', power=0, max_pp=5 WHERE id=40011;
UPDATE moves SET side_effect='[2152]', side_effect_arg='[]', power=0, max_pp=5 WHERE id=40012;
UPDATE moves SET side_effect='[2153]', side_effect_arg='[]', power=0, max_pp=5 WHERE id=40013;
