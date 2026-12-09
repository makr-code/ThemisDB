#include "themis/llm/llm_factory.h"
#include "llm/lora_framework/lora_orchestrator.h"

#include <gtest/gtest.h>

namespace {

class LoRAFactoryCleanup {
public:
    ~LoRAFactoryCleanup() {
        themis::llm::registerLoRAOrchestratorFactory(
            themis::llm::LoRAOrchestratorFactory{});
    }
};

TEST(LoRAFactoryInitialization, ExplicitInitializationProvidesLiveSharedDefault) {
    LoRAFactoryCleanup cleanup;

    themis::llm::initializeLoRAOrchestratorFactory();

    const auto first = themis::llm::createLoRAOrchestrator();
    const auto second = themis::llm::createLoRAOrchestrator();

    ASSERT_NE(first, nullptr);
    EXPECT_EQ(first, second);
    EXPECT_FALSE(first->isLoaded("factory-initialization-missing-adapter"));

}

TEST(LoRAFactoryInitialization, ExistingConcreteInstanceIsSharedWithFactory) {
    LoRAFactoryCleanup cleanup;
    auto concrete = std::make_shared<themis::llm::lora::LoRAOrchestrator>();

    themis::llm::initializeLoRAOrchestratorFactory(concrete);

    const auto first = themis::llm::createLoRAOrchestrator();
    const auto second = themis::llm::createLoRAOrchestrator();
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(first, second);
    EXPECT_FALSE(first->isLoaded("factory-initialization-missing-adapter"));

    themis::llm::initializeLoRAOrchestratorFactory(
        std::shared_ptr<themis::llm::lora::LoRAOrchestrator>{});
    EXPECT_EQ(themis::llm::createLoRAOrchestrator(), nullptr);
}

} // namespace
