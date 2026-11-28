// A fragment of the complete-task probe in ForgeProbeExecution.cmake, which
// reads this file into its source. It needs <execution>, <cstddef>, <memory>
// and <utility>, and the alias ex for std::execution.
//
// A start scheduler that can be made only from an allocator. It meets
// [exec.sched]: for its one completion channel, the scheduler and the
// attributes of its schedule sender give the same completion scheduler and
// the same completion domain, without an environment and with one.
struct allocator_only_scheduler {
    using scheduler_concept = ex::scheduler_tag;

    constexpr explicit allocator_only_scheduler(std::allocator<std::byte>) noexcept {}

    template<class Tag, class... Env>
    constexpr ex::default_domain query(const ex::get_completion_domain_t<Tag>&, const Env&...) const noexcept {
        return {};
    }

    struct sender {
        using sender_concept = ex::sender_tag;

        template<class Self, class... Env>
        static consteval ex::completion_signatures<ex::set_value_t()>
        get_completion_signatures() noexcept {
            return {};
        }

        template<class Receiver>
        struct operation {
            using operation_state_concept = ex::operation_state_tag;

            void start() & noexcept { ex::set_value(std::move(held)); }

            Receiver held;
        };

        template<ex::receiver Receiver>
        operation<Receiver> connect(Receiver to) const {
            return {std::move(to)};
        }

        struct attributes {
            template<class... Env>
            constexpr allocator_only_scheduler query(
                const ex::get_completion_scheduler_t<ex::set_value_t>&,
                const Env&...) const noexcept {
                return allocator_only_scheduler(std::allocator<std::byte>{});
            }
            template<class Tag, class... Env>
            constexpr ex::default_domain query(const ex::get_completion_domain_t<Tag>&, const Env&...) const noexcept {
                return {};
            }
        };
        constexpr attributes get_env() const noexcept { return {}; }
    };

    constexpr sender schedule() const noexcept { return {}; }
    template<class... Env>
    constexpr allocator_only_scheduler query(
        const ex::get_completion_scheduler_t<ex::set_value_t>&,
        const Env&...) const noexcept {
        return *this;
    }
    constexpr ex::forward_progress_guarantee query(const ex::get_forward_progress_guarantee_t&) const noexcept {
        return ex::forward_progress_guarantee::weakly_parallel;
    }
    friend constexpr bool operator==(const allocator_only_scheduler&,
                           const allocator_only_scheduler&) noexcept {
        return true;
    }
};
