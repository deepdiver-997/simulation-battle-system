#ifndef PET_STORAGE_KEYS_H
#define PET_STORAGE_KEYS_H

#include <utils/flat_storage.h>
#include <map>

// 内核保留 storage 键段 [999900, 999999]：仅用于 ElfPet::soulmark_storage 的
// 装配期元数据，不是效果 id，也不用于 plugin_storage；效果实现不得占用本段。
// 精灵王：技能全集（学习表 + hide_moves + 神谕新技）含 760；与神谕开关无关。
// 消耗体力 kit：同一技能全集含 1551。工厂写 int 1，缺键即 false；下场/阵亡保留，
// 随 pet 深拷贝；待命 ctx 快照不迁移到此处。不得用 operator[] 做只读查询。
namespace pet_storage {
inline constexpr int kSpiritKingFlag = 999901;
inline constexpr int kHpConsumeKit = 999902;

inline bool has_flag(const FlatStorage& storage, int key) noexcept {
    const auto it = storage.find(key);
    if (it == storage.end()) return false;
    const auto* value = storage_cast<int>(&it->second);
    return value && *value == 1;
}
}  // namespace pet_storage

#endif // PET_STORAGE_KEYS_H
