/**
 * @file host_readiness.h
 * @brief Thread-safe process-host startup and readiness aggregation.
 */
#pragma once

#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

#include <nlohmann/json.hpp>

namespace themis::server {

/**
 * @brief Aggregates actual startup outcomes for enabled host components.
 *
 * A missing or pending enabled component is never interpreted as ready.
 * Disabled components are retained in the operator-visible inventory but do
 * not participate in the readiness decision.
 */
class HostReadiness {
public:
    enum class State {
        Disabled,
        Pending,
        Ready,
        Failed
    };

    struct Component {
        bool enabled{false};
        State state{State::Disabled};
        std::string detail;
    };

    void declare(std::string name, bool enabled, std::string detail = {}) {
        std::lock_guard lock(mutex_);
        components_.insert_or_assign(
            std::move(name),
            Component{
                enabled,
                enabled ? State::Pending : State::Disabled,
                std::move(detail)
            });
    }

    void reportReady(std::string name, std::string detail = {}) {
        report(std::move(name), State::Ready, std::move(detail));
    }

    void reportFailed(std::string name, std::string detail) {
        report(std::move(name), State::Failed, std::move(detail));
    }

    [[nodiscard]] bool isReady() const {
        std::lock_guard lock(mutex_);
        bool has_enabled_component = false;
        for (const auto& [name, component] : components_) {
            (void)name;
            if (!component.enabled) {
                continue;
            }
            has_enabled_component = true;
            if (component.state != State::Ready) {
                return false;
            }
        }
        return has_enabled_component;
    }

    [[nodiscard]] nlohmann::json snapshot() const {
        std::lock_guard lock(mutex_);
        bool has_enabled_component = false;
        bool ready = true;
        nlohmann::json components = nlohmann::json::object();

        for (const auto& [name, component] : components_) {
            if (component.enabled) {
                has_enabled_component = true;
                ready = ready && component.state == State::Ready;
            }
            nlohmann::json item{
                {"enabled", component.enabled},
                {"state", stateName(component.state)}
            };
            if (!component.detail.empty()) {
                item["detail"] = component.detail;
            }
            components[name] = std::move(item);
        }

        ready = has_enabled_component && ready;
        return {
            {"ready", ready},
            {"status", ready ? "ready" : "not_ready"},
            {"components", std::move(components)}
        };
    }

private:
    void report(std::string name, State state, std::string detail) {
        std::lock_guard lock(mutex_);
        auto [it, inserted] = components_.try_emplace(std::move(name));
        (void)inserted;
        it->second.enabled = true;
        it->second.state = state;
        it->second.detail = std::move(detail);
    }

    static const char* stateName(State state) {
        switch (state) {
        case State::Disabled:
            return "disabled";
        case State::Pending:
            return "pending";
        case State::Ready:
            return "ready";
        case State::Failed:
            return "failed";
        }
        return "invalid";
    }

    mutable std::mutex mutex_;
    std::unordered_map<std::string, Component> components_;
};

} // namespace themis::server
