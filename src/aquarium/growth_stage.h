#pragma once

#include <stdint.h>

namespace aquarium {

enum class GrowthStage : uint8_t {
  Fry = 0,
  Juvenile = 1,
  Adult = 2,
  SparklingAdult = 3,
};

constexpr uint32_t kJuvenileAtMeals = 10;
constexpr uint32_t kAdultAtMeals = 50;
constexpr uint32_t kSparklingAtMeals = 200;

constexpr GrowthStage stageForMeals(uint32_t meals) {
  return meals < kJuvenileAtMeals ? GrowthStage::Fry :
      meals < kAdultAtMeals ? GrowthStage::Juvenile :
      meals < kSparklingAtMeals ? GrowthStage::Adult : GrowthStage::SparklingAdult;
}

constexpr uint32_t stageStartMeals(GrowthStage stage) {
  return stage == GrowthStage::Fry ? 0 :
      stage == GrowthStage::Juvenile ? kJuvenileAtMeals :
      stage == GrowthStage::Adult ? kAdultAtMeals : kSparklingAtMeals;
}

constexpr uint32_t nextStageAtMeals(GrowthStage stage) {
  return stage == GrowthStage::Fry ? kJuvenileAtMeals :
      stage == GrowthStage::Juvenile ? kAdultAtMeals :
      stage == GrowthStage::Adult ? kSparklingAtMeals : 0;
}

inline uint16_t stageProgressPermille(uint32_t meals) {
  const GrowthStage stage = stageForMeals(meals);
  if (stage == GrowthStage::SparklingAdult) return 1000;
  const uint32_t start = stageStartMeals(stage);
  const uint32_t end = nextStageAtMeals(stage);
  return static_cast<uint16_t>(((meals - start) * 1000u) / (end - start));
}

static_assert(kJuvenileAtMeals < kAdultAtMeals && kAdultAtMeals < kSparklingAtMeals, "ordered growth stages");
static_assert(stageForMeals(0) == GrowthStage::Fry, "new fish");
static_assert(stageForMeals(9) == GrowthStage::Fry, "last fry meal");
static_assert(stageForMeals(10) == GrowthStage::Juvenile, "juvenile unlock");
static_assert(stageForMeals(49) == GrowthStage::Juvenile, "last juvenile meal");
static_assert(stageForMeals(50) == GrowthStage::Adult, "adult unlock");
static_assert(stageForMeals(199) == GrowthStage::Adult, "last ordinary adult meal");
static_assert(stageForMeals(200) == GrowthStage::SparklingAdult, "sparkling unlock");
static_assert(stageForMeals(UINT32_MAX) == GrowthStage::SparklingAdult, "counter saturation");

}  // namespace aquarium
