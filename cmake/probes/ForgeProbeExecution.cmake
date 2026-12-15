# P2300 senders/receivers under <execution>. <execution> always exists for
# C++17 parallel policies, so it is not a discriminator; probe for P2300 API.
# The complete sample is a program check: complete means usable, so it links
# an executable on every toolchain. Each marker after it is a declaration
# check, which does not link: a declared name whose runtime is missing is
# still the vendor's, and Forge stands aside for it.
include("${CMAKE_CURRENT_LIST_DIR}/ForgeNativeChecks.cmake")
_forge_check_native_program("
    #include <execution>
    #include <concepts>
    #include <exception>
    #include <memory>
    #include <optional>
    #include <stop_token>
    #include <tuple>
    #include <utility>

    #if !defined(__cpp_lib_senders) || __cpp_lib_senders < 202506L
    #error incomplete senders feature surface
    #endif

    namespace ex = std::execution;

    // Exercise [exec.getcomplsigs] on user-defined senders. A type alias
    // alone does not require the public query to be a constant expression.
    struct query_environment {};

    struct fixed_sender {
        using sender_concept = ex::sender_tag;
        ex::env<> get_env() const noexcept { return {}; }

        template<class Self>
        static consteval auto get_completion_signatures() {
            return ex::completion_signatures<ex::set_value_t(int)>{};
        }
    };

    struct dependent_sender {
        using sender_concept = ex::sender_tag;
        ex::env<> get_env() const noexcept { return {}; }

        template<class Self, class Env>
            requires std::same_as<Env, query_environment>
        static consteval auto get_completion_signatures() {
            return ex::completion_signatures<ex::set_value_t()>{};
        }
    };

    template<class Sender, class Expected, class... Env>
    consteval bool check_signatures() {
        static_cast<void>(ex::get_completion_signatures<Sender, Env...>());
        return ex::sender_in<Sender, Env...> &&
            std::same_as<decltype(ex::get_completion_signatures<Sender, Env...>()), Expected> &&
            std::same_as<ex::completion_signatures_of_t<Sender, Env...>, Expected>;
    }

    using fixed_signatures = ex::completion_signatures<ex::set_value_t(int)>;
    static_assert(check_signatures<fixed_sender, fixed_signatures>());
    static_assert(!ex::dependent_sender<fixed_sender>);
    static_assert(check_signatures<fixed_sender, fixed_signatures, query_environment>());
    static_assert(ex::dependent_sender<dependent_sender>);
    static_assert(!ex::sender_in<dependent_sender>);
    static_assert(check_signatures<dependent_sender,
        ex::completion_signatures<ex::set_value_t()>, query_environment>());

    struct callback_fn {
        void operator()() noexcept {}
    };

    struct probe_receiver {
        using receiver_concept = std::execution::receiver_tag;

        std::execution::env<> get_env() const noexcept { return {}; }
        void set_value(int) && noexcept {}
        void set_error(std::exception_ptr) && noexcept {}
        void set_stopped() && noexcept {}
    };

    struct probe_allocator_env {
        std::allocator<int> query(const std::get_scheduler_allocator_t&) const noexcept {
            return {};
        }
    };

    struct probe_apply_tag {};

    struct probe_apply_domain {
        template<class Sender>
        int apply_sender(probe_apply_tag, Sender&&, int offset) const noexcept {
            return offset;
        }
    };

    int main(int argc, char**) {
        std::inplace_stop_source stop_source;
        auto stop_token = stop_source.get_token();
        std::inplace_stop_callback callback(stop_token, callback_fn{});
        static_assert(std::stoppable_token<decltype(stop_token)>);
        static_assert(std::unstoppable_token<std::never_stop_token>);
        using get_env_cpo = std::execution::get_env_t;
        const get_env_cpo* get_env_probe = &std::execution::get_env;
        (void)get_env_probe;
        static_assert(std::same_as<decltype(std::get_scheduler_allocator),
                                   const std::get_scheduler_allocator_t>);
        decltype(auto) allocator = std::get_scheduler_allocator(probe_allocator_env{});
        static_assert(std::same_as<decltype(allocator), std::allocator<int>>);
        (void)allocator;
        static_assert(std::execution::receiver<probe_receiver>);
        static_assert(std::same_as<
            decltype(std::execution::get_env(
                std::declval<const probe_receiver&>())),
            std::execution::env<>>);

        std::execution::run_loop loop;
        auto scheduler = loop.get_scheduler();
        static_assert(std::execution::scheduler<decltype(scheduler)>);
        auto scheduled = std::execution::schedule(scheduler);
        static_assert(std::execution::sender_in<
            decltype(scheduled), std::execution::env<>>);
        static_assert(std::same_as<
            std::execution::completion_signatures_of_t<
                decltype(scheduled), std::execution::env<>>,
            std::execution::completion_signatures<
                std::execution::set_value_t()>>);
        using sender_marker = std::execution::sender_tag;
        using scheduler_marker = std::execution::scheduler_tag;
        using receiver_marker = std::execution::receiver_tag;
        using operation_marker = std::execution::operation_state_tag;
        sender_marker* sender_marker_probe = nullptr;
        scheduler_marker* scheduler_marker_probe = nullptr;
        receiver_marker* receiver_marker_probe = nullptr;
        operation_marker* operation_marker_probe = nullptr;
        (void)sender_marker_probe;
        (void)scheduler_marker_probe;
        (void)receiver_marker_probe;
        (void)operation_marker_probe;
        using await_adaptor_cpo =
            std::execution::get_await_completion_adaptor_t;
        const await_adaptor_cpo* await_adaptor_probe =
            &std::execution::get_await_completion_adaptor;
        (void)await_adaptor_probe;
        using as_awaitable_cpo = std::execution::as_awaitable_t;
        const as_awaitable_cpo* as_awaitable_probe =
            &std::execution::as_awaitable;
        (void)as_awaitable_probe;

        auto initial = std::execution::just(1);
        auto departure = std::execution::schedule_from(initial);
        static_assert(std::execution::sender<decltype(departure)>);
        auto&& transformed = std::execution::transform_sender(
            initial, std::execution::env<>{});
        auto applied = std::execution::apply_sender(
            probe_apply_domain{}, probe_apply_tag{}, transformed, 3);
        if (applied != 3) {
            return 2;
        }
        static_assert(std::same_as<
            std::execution::completion_signatures_of_t<
                decltype(initial), std::execution::env<>>,
            std::execution::completion_signatures<
                std::execution::set_value_t(int)>>);
        auto operation = std::execution::connect(
            std::execution::just(0), probe_receiver{});
        static_assert(std::execution::operation_state<decltype(operation)>);
        std::execution::start(operation);
        auto pipeline = std::execution::when_all(
            std::execution::then(
                std::execution::starts_on(
                    scheduler, std::move(initial)),
                [](int value) { return value + 1; }),
            std::execution::continues_on(
                std::execution::just(2), scheduler));
        using signatures [[maybe_unused]] = std::execution::completion_signatures_of_t<
            decltype(pipeline), std::execution::env<>>;
        static_assert(std::execution::sender_in<
            decltype(pipeline), std::execution::env<>>);
        using result_type = decltype(
            std::this_thread::sync_wait(std::move(pipeline)));
        static_assert(std::same_as<
            result_type, std::optional<std::tuple<int, int>>>);

        if (argc == 0) {
            auto result = std::this_thread::sync_wait(std::move(pipeline));
            return result ? 0 : 1;
        }
        return 0;
    }
" FORGE_SENDERS_FULL)
_forge_check_native_declaration("
    #include <execution>
    #if !defined(__cpp_lib_senders)
    #error no senders feature macro
    #endif
    int main() { return 0; }
" FORGE_SENDERS_PARTIAL_MACRO)
_forge_check_native_declaration("
    #include <execution>
    int main() {
        auto s = std::execution::just(1);
        (void)s;
        return 0;
    }
" FORGE_SENDERS_PARTIAL_FACTORY)

# A type marker can be a forward declaration. For the three CPO markers
# below, also check that the corresponding object has the expected type.
function(_forge_probe_sender_type key type)
    _forge_check_native_declaration("
    #include <execution>
    using probe = std::execution::${type};
    int main() {
        probe* p = nullptr;
        (void)p;
        return 0;
    }
" FORGE_SENDERS_PARTIAL_${key})
endfunction()

function(_forge_probe_sender_cpo key name)
    _forge_check_native_declaration("
    #include <execution>
    using probe = std::execution::${name}_t;
    int main() {
        const probe* p = &std::execution::${name};
        (void)p;
        return 0;
    }
" FORGE_SENDERS_PARTIAL_${key})
endfunction()

_forge_probe_sender_type(SET_VALUE set_value_t)
_forge_probe_sender_type(SET_ERROR set_error_t)
_forge_probe_sender_type(SET_STOPPED set_stopped_t)
_forge_probe_sender_type(CONNECT connect_t)
_forge_probe_sender_type(START start_t)
_forge_probe_sender_cpo(GET_ENV get_env)
# Either public name alone conflicts with the backport.
_forge_check_native_declaration("
    #include <execution>
    using probe = decltype(std::get_scheduler_allocator);
    int main() { return 0; }
" FORGE_SENDERS_PARTIAL_GET_SCHEDULER_ALLOCATOR)
_forge_check_native_declaration("
    #include <execution>
    using probe = std::get_scheduler_allocator_t;
    int main() { return 0; }
" FORGE_SENDERS_PARTIAL_GET_SCHEDULER_ALLOCATOR_TYPE)
_forge_probe_sender_type(AWAIT_ADAPTOR get_await_completion_adaptor_t)
_forge_probe_sender_cpo(AS_AWAITABLE as_awaitable)
_forge_probe_sender_cpo(SCHEDULE_FROM schedule_from)
_forge_check_native_declaration("
    #include <execution>
    int main() {
        auto sender = std::execution::just(1);
        auto&& transformed = std::execution::transform_sender(
            sender, std::execution::env<>{});
        (void)transformed;
        return 0;
    }
" FORGE_SENDERS_PARTIAL_TRANSFORM_SENDER)
_forge_check_native_declaration("
    #include <execution>
    struct probe_tag {};
    struct probe_domain {
        template<class Sender>
        int apply_sender(probe_tag, Sender&&) const noexcept { return 0; }
    };
    int main() {
        auto sender = std::execution::just(1);
        return std::execution::apply_sender(
            probe_domain{}, probe_tag{}, sender);
    }
" FORGE_SENDERS_PARTIAL_APPLY_SENDER)
_forge_probe_sender_type(SENDER_MARKER sender_tag)
_forge_probe_sender_type(SCHEDULER_MARKER scheduler_tag)
_forge_probe_sender_type(RECEIVER_MARKER receiver_tag)
_forge_probe_sender_type(OPERATION_MARKER operation_state_tag)
set(FORGE_SENDERS_PARTIAL FALSE)
foreach(_forge_marker IN LISTS _forge_sender_markers)
    if(${_forge_marker})
        set(FORGE_SENDERS_PARTIAL TRUE)
        break()
    endif()
endforeach()
unset(_forge_marker)

# The task cohort of <execution>: the task family, the parallel scheduler
# family and the replacement SPI they share. Each is observed on its own, by
# name. A using-declaration names an entity without asking for a complete
# class, a default template argument or a definition, so a forward
# declaration is seen and nothing is instantiated. It sits in a namespace of
# its own, where no global name can conflict with it. These are declaration
# checks: they do not link.
macro(_forge_probe_execution_name _result _qualified_name)
    _forge_check_native_declaration("
    #include <execution>
    namespace forge_probe_scope {
    using ${_qualified_name};
    }
    int main() { return 0; }
" ${_result})
endmacro()
# A library can declare only a signature query or its associated concepts
# before it advertises the feature macro or any of the usual core markers.
if(NOT FORGE_SENDERS_PARTIAL)
    foreach(_forge_signature_name IN ITEMS get_completion_signatures dependent_sender dependent_sender_error)
        unset(_forge_signature_declared CACHE)
        _forge_probe_execution_name(_forge_signature_declared std::execution::${_forge_signature_name})
        if(_forge_signature_declared)
            set(FORGE_SENDERS_PARTIAL TRUE)
            break()
        endif()
    endforeach()
    unset(_forge_signature_declared CACHE)
    unset(_forge_signature_name)
endif()
macro(_forge_probe_execution_macro _result _macro_name)
    _forge_check_native_declaration("
    #include <execution>
    #if defined(__has_include)
    #if __has_include(<version>)
    #include <version>
    #endif
    #endif
    #if !defined(${_macro_name})
    #error no ${_macro_name}
    #endif
    int main() { return 0; }
" ${_result})
endmacro()

# Each row supplies both the declaration check and the diagnostic spelling.
macro(_forge_probe_execution_marker _family _key _name)
    set(_forge_marker_result FORGE_${_family}_PARTIAL_${_key})
    if("${_key}" STREQUAL "MACRO")
        _forge_probe_execution_macro(${_forge_marker_result} ${_name})
    elseif("${_family}" STREQUAL "PARALLEL_SPI")
        _forge_probe_execution_name(${_forge_marker_result}
            std::execution::parallel_scheduler_replacement::${_name})
    else()
        _forge_probe_execution_name(${_forge_marker_result} std::execution::${_name})
    endif()
    if(${_forge_marker_result})
        string(TOLOWER "${_family}" _forge_marker_family)
        list(APPEND _forge_${_forge_marker_family}_markers "${_name}")
    endif()
endmacro()

set(_forge_task_markers "")
set(_forge_parallel_scheduler_markers "")
set(_forge_parallel_spi_markers "")
_forge_probe_execution_marker(TASK MACRO __cpp_lib_task)
_forge_probe_execution_marker(TASK TASK task)
_forge_probe_execution_marker(TASK TASK_SCHEDULER task_scheduler)
_forge_probe_execution_marker(TASK WITH_ERROR with_error)
_forge_probe_execution_marker(PARALLEL_SCHEDULER MACRO __cpp_lib_parallel_scheduler)
_forge_probe_execution_marker(PARALLEL_SCHEDULER TYPE parallel_scheduler)
_forge_probe_execution_marker(PARALLEL_SCHEDULER GETTER get_parallel_scheduler)
_forge_probe_execution_marker(PARALLEL_SPI RECEIVER_PROXY receiver_proxy)
_forge_probe_execution_marker(PARALLEL_SPI BULK_ITEM_RECEIVER_PROXY bulk_item_receiver_proxy)
_forge_probe_execution_marker(PARALLEL_SPI BACKEND parallel_scheduler_backend)
_forge_probe_execution_marker(PARALLEL_SPI QUERY query_parallel_scheduler_backend)
unset(_forge_marker_result)
unset(_forge_marker_family)

foreach(_forge_family IN ITEMS TASK PARALLEL_SCHEDULER PARALLEL_SPI)
    string(TOLOWER "${_forge_family}" _forge_family_lower)
    if(_forge_${_forge_family_lower}_markers)
        set(FORGE_${_forge_family}_PARTIAL TRUE)
        list(JOIN _forge_${_forge_family_lower}_markers ", " _forge_${_forge_family_lower}_markers)
    else()
        set(FORGE_${_forge_family}_PARTIAL FALSE)
    endif()
endforeach()
unset(_forge_family)
unset(_forge_family_lower)

# A complete native task is looked for only on a complete native core, which
# it needs. Both parts are program checks: a task that is declared and cannot
# be linked is not complete. The probe is in two parts so that the diagnostic
# can name the start-scheduler arm that separates the current task from an
# older one. The first part also schedules through the erased scheduler.
set(_forge_task_full FALSE)
set(_forge_task_missing "")
if(FORGE_SENDERS_FULL AND FORGE_TASK_PARTIAL)
    _forge_check_native_program("
    #include <execution>
    #include <concepts>
    #include <coroutine>
    #include <cstddef>
    #include <exception>
    #include <memory>
    #include <stop_token>
    #include <utility>

    #if !defined(__cpp_lib_task) || __cpp_lib_task < 202506L
    #error no task feature macro
    #endif

    namespace ex = std::execution;

    static_assert(std::same_as<ex::task<>, ex::task<void, ex::env<>>>);
    static_assert(std::same_as<ex::task<int>::allocator_type, std::allocator<std::byte>>);
    static_assert(std::same_as<ex::task<int>::start_scheduler_type, ex::task_scheduler>);
    static_assert(std::same_as<ex::task<int>::stop_source_type, std::inplace_stop_source>);
    static_assert(std::same_as<ex::task<int>::stop_token_type, std::inplace_stop_token>);
    static_assert(std::same_as<
        ex::task<int>::error_types,
        ex::completion_signatures<ex::set_error_t(std::exception_ptr)>>);
    static_assert(ex::sender<ex::task<int>>);
    static_assert(ex::scheduler<ex::inline_scheduler>);
    static_assert(ex::scheduler<ex::task_scheduler>);
    static_assert(std::same_as<decltype(ex::with_error{1}), ex::with_error<int>>);

    struct probe_environment {
        using start_scheduler_type = ex::inline_scheduler;
        using error_types = ex::completion_signatures<ex::set_error_t(int)>;
    };

    // The completion signatures through the public query, as a set: the
    // value, each configured error and stopped, in any order.
    template<class Signatures, class Signature>
    inline constexpr bool probe_has = false;
    template<class... All, class Signature>
    inline constexpr bool probe_has<ex::completion_signatures<All...>, Signature> =
        (std::same_as<All, Signature> || ...);
    template<class Signatures>
    inline constexpr std::size_t probe_count = 0;
    template<class... All>
    inline constexpr std::size_t probe_count<ex::completion_signatures<All...>> = sizeof...(All);

    using typed_signatures =
        ex::completion_signatures_of_t<ex::task<int, probe_environment>, ex::env<>>;
    static_assert(probe_count<typed_signatures> == 3);
    static_assert(probe_has<typed_signatures, ex::set_value_t(int)>);
    static_assert(probe_has<typed_signatures, ex::set_error_t(int)>);
    static_assert(probe_has<typed_signatures, ex::set_stopped_t()>);
    using default_signatures = ex::completion_signatures_of_t<ex::task<>, ex::env<>>;
    static_assert(probe_count<default_signatures> == 3);
    static_assert(probe_has<default_signatures, ex::set_value_t()>);
    static_assert(probe_has<default_signatures, ex::set_error_t(std::exception_ptr)>);
    static_assert(probe_has<default_signatures, ex::set_stopped_t()>);

    // [exec.task.scheduler] adds stopped only for a stoppable environment.
    struct stoppable_environment {
        std::inplace_stop_token query(const std::get_stop_token_t&) const noexcept { return {}; }
    };
    using scheduled = decltype(ex::schedule(std::declval<ex::task_scheduler&>()));
    using unstoppable = ex::completion_signatures_of_t<scheduled, ex::env<>>;
    using stoppable = ex::completion_signatures_of_t<scheduled, stoppable_environment>;
    static_assert(probe_count<unstoppable> == 1);
    static_assert(probe_has<unstoppable, ex::set_value_t()>);
    static_assert(probe_count<stoppable> == 2);
    static_assert(probe_has<stoppable, ex::set_value_t()>);
    static_assert(probe_has<stoppable, ex::set_stopped_t()>);

    struct schedule_receiver {
        using receiver_concept = ex::receiver_tag;
        ex::env<> get_env() const noexcept { return {}; }
        void set_value() && noexcept {}
    };

    ex::task<int, probe_environment> probe_task(bool fails) {
        if (fails) {
            co_yield ex::with_error{1};
        }
        co_return 2;
    }

    struct probe_receiver {
        using receiver_concept = ex::receiver_tag;

        struct environment {
            ex::inline_scheduler query(const ex::get_start_scheduler_t&) const noexcept {
                return {};
            }
        };

        environment get_env() const noexcept { return {}; }
        void set_value(int) && noexcept {}
        void set_error(int) && noexcept {}
        void set_stopped() && noexcept {}
    };

    // An allocator that is not std::allocator, for the erased scheduler.
    template<class Type>
    struct probe_allocator {
        using value_type = Type;

        explicit probe_allocator(int* counter) noexcept : allocations(counter) {}
        template<class Other>
        probe_allocator(const probe_allocator<Other>& other) noexcept
            : allocations(other.allocations) {}

        Type* allocate(std::size_t units) {
            ++*allocations;
            return std::allocator<Type>{}.allocate(units);
        }
        void deallocate(Type* pointer, std::size_t units) noexcept {
            std::allocator<Type>{}.deallocate(pointer, units);
        }
        template<class Other>
        bool operator==(const probe_allocator<Other>& other) const noexcept {
            return allocations == other.allocations;
        }

        int* allocations;
    };

    int main(int argc, char**) {
        int allocation_count = 0;
        ex::task_scheduler erased(ex::inline_scheduler{}, probe_allocator<std::byte>{&allocation_count});
        ex::task_scheduler copy(erased);
        const bool equal = erased == copy && erased == ex::inline_scheduler{};
        auto scheduled_operation = ex::connect(ex::schedule(erased), schedule_receiver{});
        ex::start(scheduled_operation);
        auto operation = ex::connect(probe_task(argc == 0), probe_receiver{});
        ex::start(operation);
        return equal ? 0 : 1;
    }
" FORGE_TASK_FULL_SURFACE)
    # [task.state]/4: a start scheduler that can be made only from the
    # scheduler allocator of the receiver's environment. A task with the
    # earlier ladder (scheduler, then default construction) cannot start it.
    # The scheduler, kept in a file of its own so that a test can hold it to
    # the repository's scheduler parity check, meets [exec.sched]: it and its
    # schedule sender give the same value completion scheduler and the same
    # value completion domain, with and without an environment.
    file(READ "${CMAKE_CURRENT_LIST_DIR}/ForgeProbeAllocatorOnlyScheduler.hpp"
        _forge_allocator_only_scheduler)
    _forge_check_native_program("
    #include <execution>
    #include <concepts>
    #include <coroutine>
    #include <cstddef>
    #include <exception>
    #include <memory>
    #include <utility>

    namespace ex = std::execution;

${_forge_allocator_only_scheduler}

    static_assert(ex::scheduler<allocator_only_scheduler>);
    template<class Source>
    concept names_the_scheduler = requires(const Source& source) {
        { ex::get_completion_scheduler<ex::set_value_t>(source) }
            -> std::same_as<allocator_only_scheduler>;
        { ex::get_completion_scheduler<ex::set_value_t>(source, ex::env<>{}) }
            -> std::same_as<allocator_only_scheduler>;
    };
    static_assert(names_the_scheduler<allocator_only_scheduler>);
    static_assert(names_the_scheduler<
        decltype(ex::get_env(ex::schedule(std::declval<allocator_only_scheduler&>())))>);
    template<class Source>
    concept names_the_domain = requires(const Source& source) {
        { ex::get_completion_domain<ex::set_value_t>(source) } -> std::same_as<ex::default_domain>;
        { ex::get_completion_domain<ex::set_value_t>(source, ex::env<>{}) }
            -> std::same_as<ex::default_domain>;
    };
    static_assert(names_the_domain<allocator_only_scheduler>);
    static_assert(names_the_domain<
        decltype(ex::get_env(ex::schedule(std::declval<allocator_only_scheduler&>())))>);

    struct probe_environment {
        using start_scheduler_type = allocator_only_scheduler;
    };

    ex::task<void, probe_environment> probe_task() { co_return; }

    struct probe_receiver {
        using receiver_concept = ex::receiver_tag;

        struct environment {
            std::allocator<std::byte> query(const std::get_scheduler_allocator_t&) const noexcept {
                return {};
            }
        };

        environment get_env() const noexcept { return {}; }
        void set_value() && noexcept {}
        void set_error(std::exception_ptr) && noexcept {}
        void set_stopped() && noexcept {}
    };

    int main() {
        const allocator_only_scheduler made(std::allocator<std::byte>{});
        const bool agree =
            ex::get_completion_scheduler<ex::set_value_t>(made, ex::env<>{}) ==
            ex::get_completion_scheduler<ex::set_value_t>(
                ex::get_env(ex::schedule(made)), ex::env<>{});
        auto operation = ex::connect(probe_task(), probe_receiver{});
        ex::start(operation);
        return agree ? 0 : 1;
    }
" FORGE_TASK_FULL_ALLOCATOR_START)
    if(FORGE_TASK_FULL_SURFACE AND FORGE_TASK_FULL_ALLOCATOR_START)
        set(_forge_task_full TRUE)
    elseif(FORGE_TASK_FULL_SURFACE)
        set(_forge_task_missing
            "its start cannot make a start scheduler from the scheduler allocator alone ([task.state]/4)")
    else()
        set(_forge_task_missing "the task surface sample does not compile and link")
    endif()
elseif(FORGE_TASK_PARTIAL)
    set(_forge_task_missing "there is no complete native sender core for it")
endif()

# One ownership decision for the whole cohort. Forge's <execution> is a
# single injection: the sender core with the stage-1 task subset and the
# replacement SPI. A cohort marker without a native core therefore makes the
# cohort partial, exactly as a core declaration does, so that the injection
# cannot land on top of a vendor's macro or name.
set(_forge_senders_core_partial ${FORGE_SENDERS_PARTIAL})
if(FORGE_TASK_PARTIAL OR FORGE_PARALLEL_SCHEDULER_PARTIAL OR FORGE_PARALLEL_SPI_PARTIAL)
    set(FORGE_SENDERS_PARTIAL TRUE)
endif()
_forge_decide("std::execution (P2300 senders/receivers)" SENDERS FORGE_SENDERS_FULL FORGE_SENDERS_PARTIAL)
# The stand-aside macro covers partial natives too. Forge bulk needs the complete result.
if(FORGE_SENDERS_FULL)
    target_compile_definitions(${FORGE_BACKPORT_TARGET} INTERFACE FORGE_NATIVE_SENDERS_COMPLETE=1)
elseif(FORGE_SENDERS_PARTIAL)
    target_compile_definitions(${FORGE_BACKPORT_TARGET} INTERFACE FORGE_NATIVE_SENDERS_COMPLETE=0)
endif()

# Observations only. A literal wait implementation can reject a sender
# without a value completion domain even when the native core is complete.
function(_forge_observe_plain_waits)
    set(senders UNKNOWN)
    set(task UNKNOWN)
    set(program [=[
        #include <execution>
        #include <utility>
        namespace ex = std::execution;
        struct sample {
            using sender_concept = ex::sender_tag;
            template<class Self, class... Env>
            static consteval ex::completion_signatures<ex::set_value_t(int)>
            get_completion_signatures() noexcept { return {}; }

            template<class Receiver>
            struct operation {
                using operation_state_concept = ex::operation_state_tag;
                Receiver receiver;
                void start() & noexcept { ex::set_value(std::move(receiver), 42); }
            };
            template<class Receiver>
            operation<Receiver> connect(Receiver receiver) const {
                return {std::move(receiver)};
            }
            @attributes@
        };

        int main() {
            auto first = std::this_thread::sync_wait(sample{});
            auto second = std::this_thread::sync_wait_with_variant(sample{});
            return first && second ? 0 : 1;
        }
    ]=])
    set(domain [=[
        struct attributes {
            template<class... Env>
            ex::default_domain query(
                const ex::get_completion_domain_t<ex::set_value_t>&,
                const Env&...) const noexcept { return {}; }
        };
        attributes get_env() const noexcept { return {}; }
    ]=])
    set(attributes "${domain}")
    string(CONFIGURE "${program}" control @ONLY)
    _forge_check_native_program("${control}" _forge_wait_control)
    if(_forge_wait_control)
        set(attributes "")
        string(CONFIGURE "${program}" plain @ONLY)
        _forge_check_native_program("${plain}" _forge_wait_plain)
        if(_forge_wait_plain)
            set(senders ACCEPTED)
        else()
            set(senders REJECTED)
        endif()
    endif()

    if(_forge_task_full)
        # Exercise the same coroutine and waits with and without the value
        # domain. A successful sample sender alone says nothing about task.
        set(program [=[
            #include <execution>
            #include <coroutine>
            #include <utility>
            namespace ex = std::execution;
            ex::task<int> answer() { co_return 42; }
            @adapter@
            int main() {
                auto first = std::this_thread::sync_wait(@source@);
                auto second = std::this_thread::sync_wait_with_variant(@source@);
                return first && second ? 0 : 1;
            }
        ]=])
        set(adapter "
            struct with_domain {
                using sender_concept = ex::sender_tag;
                ex::task<int> child;
                ${domain}

                template<class Self, class... Env>
                static consteval auto get_completion_signatures() {
                    return ex::get_completion_signatures<ex::task<int>, Env...>();
                }

                template<class Receiver>
                decltype(auto) connect(Receiver&& receiver) && {
                    return ex::connect(std::move(child), std::forward<Receiver>(receiver));
                }
            };
        ")
        set(source "with_domain{answer()}")
        string(CONFIGURE "${program}" control @ONLY)
        _forge_check_native_program("${control}" _forge_wait_task_control)
        if(_forge_wait_task_control)
            set(adapter "")
            set(source "answer()")
            string(CONFIGURE "${program}" plain @ONLY)
            _forge_check_native_program("${plain}" _forge_wait_task)
            if(_forge_wait_task)
                set(task ACCEPTED)
            else()
                set(task REJECTED)
            endif()
        endif()
    endif()
    foreach(kind IN ITEMS senders task)
        string(TOUPPER "${kind}" label)
        message(STATUS "CC Forge probe: ${label}_PLAIN_WAIT=${${kind}}")
        if(${kind} STREQUAL "REJECTED")
            message(WARNING "CC Forge: ${label}_PLAIN_WAIT=REJECTED. Native waits may require a value completion domain under [exec.sync.wait]/4. See docs/backports/execution.md#wait-portability. Native handoff is unchanged.")
        endif()
    endforeach()
endfunction()

if(FORGE_SENDERS_FULL)
    _forge_observe_plain_waits()
endif()

function(_forge_check_task_coroutines result_var)
    # Match the task header's gate with the active single-config build flags.
    # Leave every other probe's try-compile configuration unchanged.
    get_property(_forge_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(NOT _forge_multi_config)
        set(CMAKE_TRY_COMPILE_CONFIGURATION "${CMAKE_BUILD_TYPE}")
    endif()
    unset(_forge_task_coroutines CACHE)
    _forge_check_native_declaration("
        #if !defined(__cpp_impl_coroutine) || __cpp_impl_coroutine < 201902L
        #error task requires coroutine support
        #endif
        int main() { return 0; }
    " _forge_task_coroutines)
    if(_forge_task_coroutines)
        set(${result_var} TRUE PARENT_SCOPE)
    else()
        set(${result_var} FALSE PARENT_SCOPE)
    endif()
    unset(_forge_task_coroutines CACHE)
endfunction()

# Check the public parallel surface before asking the linker for a provider.
# Use the policy objects themselves as the discriminator. A native core may
# ship without policies, and the scheduler macro alone cannot identify an SPI.
function(_forge_probe_parallel out)
    set(${out} FALSE PARENT_SCOPE)
    get_property(multi GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(NOT multi AND CMAKE_BUILD_TYPE)
        set(CMAKE_TRY_COMPILE_CONFIGURATION "${CMAKE_BUILD_TYPE}")
    endif()
    unset(_forge_native_par CACHE)
    _forge_check_native_declaration([=[
        #include <execution>
        using policy = decltype(std::execution::par);
    ]=] _forge_native_par)
    set(surface [=[
        #include <execution>
        #include <concepts>
        #include <cstddef>
        #include <exception>
        #include <memory>
        #include <optional>
        #include <span>
        #include <stop_token>
        #include <type_traits>

        namespace ex = std::execution;
        namespace spi = ex::parallel_scheduler_replacement;
        using backend = spi::parallel_scheduler_backend;
        using items = spi::bulk_item_receiver_proxy;
        using receiver = spi::receiver_proxy;
        using storage = std::span<std::byte>;
        using getter = ex::parallel_scheduler (*)();
        using query = std::shared_ptr<backend> (*)();
        static_assert(std::is_convertible_v<decltype(&ex::get_parallel_scheduler), getter>);
        static_assert(std::is_convertible_v<decltype(&spi::query_parallel_scheduler_backend), query>);
        static_assert(ex::scheduler<ex::parallel_scheduler>);
        static_assert(std::has_virtual_destructor_v<backend>);
        using schedule_slot = void (backend::*)(receiver&, storage) noexcept;
        using bulk_slot = void (backend::*)(std::size_t, items&, storage) noexcept;
        static_assert(std::same_as<decltype(&backend::schedule), schedule_slot>);
        static_assert(std::same_as<decltype(&backend::schedule_bulk_chunked), bulk_slot>);
        static_assert(std::same_as<decltype(&backend::schedule_bulk_unchunked), bulk_slot>);
        static_assert(std::derived_from<items, receiver>);
        template<class Proxy>
        concept completions = requires(Proxy& r, const Proxy& env, std::exception_ptr e) {
            { r.set_value() } noexcept -> std::same_as<void>;
            { r.set_error(e) } noexcept -> std::same_as<void>;
            { r.set_stopped() } noexcept -> std::same_as<void>;
            { env.template try_query<std::inplace_stop_token>(std::get_stop_token) }
                noexcept -> std::same_as<std::optional<std::inplace_stop_token>>;
        };
        static_assert(completions<receiver> && completions<items>);
        static_assert(requires(items& r) {
            { r.execute(std::size_t{}, std::size_t{}) } noexcept -> std::same_as<void>;
        });
        struct implementation final : backend {
            void schedule(receiver&, storage) noexcept override {}
            void schedule_bulk_chunked(std::size_t, items&, storage) noexcept override {}
            void schedule_bulk_unchunked(std::size_t, items&, storage) noexcept override {}
        };
        static_assert(!std::is_abstract_v<implementation>);
        static_assert(ex::sender<decltype(ex::schedule(ex::get_parallel_scheduler()))>);
    ]=])
    if(_forge_native_par)
        string(APPEND surface [=[
            static_assert(ex::sender<decltype(ex::bulk_chunked(
                ex::schedule(ex::get_parallel_scheduler()), ex::par, 2, [](int, int) {}))>);
            static_assert(ex::sender<decltype(ex::bulk_unchunked(
                ex::schedule(ex::get_parallel_scheduler()), ex::par, 2, [](int) {}))>);
        ]=])
    endif()
    unset(_forge_parallel_surface CACHE)
    _forge_check_native_declaration("${surface}" _forge_parallel_surface)
    if(NOT _forge_parallel_surface)
        message(STATUS "CC Forge probe: PARALLEL_SURFACE=INCOMPLETE")
        return()
    endif()

    message(STATUS "CC Forge probe: PARALLEL_SURFACE=DECLARED")
    # Keep both references live even under optimization and LTO.
    string(APPEND surface [=[
        int main() {
            getter volatile get = &ex::get_parallel_scheduler;
            query volatile ask = &spi::query_parallel_scheduler_backend;
            (void)get();
            return ask() ? 0 : 1;
        }
    ]=])
    _forge_check_native_program("${surface}" _forge_parallel_link)
    if(_forge_parallel_link)
        message(STATUS "CC Forge probe: PARALLEL_LINK=PASSED")
        set(${out} TRUE PARENT_SCOPE)
    else()
        message(STATUS "CC Forge probe: PARALLEL_LINK=FAILED")
        message(WARNING "CC Forge: the native parallel scheduler is declared but the provider does not link. Forge stands aside.")
    endif()
endfunction()

function(_forge_probe_parallel_threads out)
    get_property(multi GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(NOT multi)
        set(CMAKE_TRY_COMPILE_CONFIGURATION "${CMAKE_BUILD_TYPE}")
    endif()
    _forge_check_native_program([=[
        #include <condition_variable>
        #include <mutex>
        #include <thread>
        int main() {
            std::mutex m;
            std::condition_variable cv;
            std::thread worker([&] {
                std::lock_guard lock(m);
                cv.notify_one();
            });
            worker.join();
        }
    ]=] _forge_parallel_threads)
    if(_forge_parallel_threads)
        set(${out} TRUE PARENT_SCOPE)
    else()
        set(${out} FALSE PARENT_SCOPE)
    endif()
endfunction()

# One decision for the frontend, the component and the source guard.
set(_forge_parallel_injected FALSE)
set(_forge_parallel_available FALSE)
set(_forge_parallel_complete FALSE)
set(FORGE_HAS_NATIVE_TASK FALSE)
set(FORGE_HAS_STD_TASK FALSE)
if(FORGE_FORCE_SENDERS_BACKPORT
        OR (NOT FORGE_SENDERS_FULL AND NOT FORGE_SENDERS_PARTIAL))
    set(_forge_parallel_injected TRUE)
    _forge_probe_parallel_threads(_forge_parallel_available)
    _forge_check_task_coroutines(FORGE_HAS_STD_TASK)
    message(STATUS "CC Forge probe: TASK=BACKPORT")
    message(STATUS "CC Forge probe: PARALLEL_SCHEDULER=BACKPORT")
    message(STATUS "CC Forge probe: PARALLEL_SPI=BACKPORT")
    message(STATUS "CC Forge: std::execution::task backport enabled (stage 1 subset; no task or parallel scheduler feature macro)")
else()
    if(_forge_task_full)
        set(FORGE_HAS_NATIVE_TASK TRUE)
        message(STATUS "CC Forge probe: TASK=COMPLETE")
        message(STATUS "CC Forge: std::execution::task native support detected")
    elseif(FORGE_TASK_PARTIAL)
        message(STATUS "CC Forge probe: TASK=PARTIAL")
        message(WARNING "CC Forge: a PARTIAL native std::execution::task cohort is present in C++${_forge_std} mode (${_forge_task_markers}): ${_forge_task_missing}. Forge stands aside and leaves the vendor's declarations and feature macro as they are; std::execution::task is not usable through Forge here.")
    else()
        message(STATUS "CC Forge probe: TASK=UNAVAILABLE")
        if(FORGE_SENDERS_FULL)
            message(STATUS "CC Forge: the native std::execution core is complete, and std::execution::task, task_scheduler and with_error are missing from it. Under the conservative handoff Forge does not add its task to a native core, so they are unavailable.")
        endif()
    endif()
    if(FORGE_SENDERS_FULL AND (FORGE_PARALLEL_SCHEDULER_PARTIAL OR FORGE_PARALLEL_SPI_PARTIAL))
        _forge_probe_parallel(_forge_parallel_complete)
    endif()
    if(_forge_parallel_complete)
        message(STATUS "CC Forge probe: PARALLEL_SCHEDULER=COMPLETE")
    elseif(FORGE_PARALLEL_SCHEDULER_PARTIAL)
        message(STATUS "CC Forge probe: PARALLEL_SCHEDULER=PARTIAL")
        message(WARNING "CC Forge: native std::execution::parallel_scheduler markers are present in C++${_forge_std} mode (${_forge_parallel_scheduler_markers}). Forge stands aside and supplies no provider.")
    else()
        message(STATUS "CC Forge probe: PARALLEL_SCHEDULER=UNAVAILABLE")
    endif()
    if(_forge_parallel_complete)
        message(STATUS "CC Forge probe: PARALLEL_SPI=COMPLETE")
    elseif(FORGE_PARALLEL_SPI_PARTIAL)
        message(STATUS "CC Forge probe: PARALLEL_SPI=PARTIAL")
        message(WARNING "CC Forge: the vendor owns names of std::execution::parallel_scheduler_replacement in C++${_forge_std} mode (${_forge_parallel_spi_markers}). Forge stands aside and declares no second replacement interface.")
    else()
        message(STATUS "CC Forge probe: PARALLEL_SPI=UNAVAILABLE")
    endif()
    if(NOT FORGE_SENDERS_FULL AND NOT _forge_senders_core_partial)
        message(WARNING "CC Forge: task cohort markers are present without any native std::execution core declaration. Forge does not inject <execution> over them.")
    endif()
endif()
unset(_forge_task_full)
unset(_forge_task_missing)
unset(_forge_task_markers)
unset(_forge_parallel_scheduler_markers)
unset(_forge_parallel_spi_markers)
unset(_forge_senders_core_partial)
