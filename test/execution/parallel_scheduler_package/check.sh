# Sourced by verify-install-package.sh with its build and generator helpers.
source_dir="${REPO_ROOT}/test/execution/parallel_scheduler_package"
producer="${BUILD_ROOT}/parallel-export"
consumer="${BUILD_ROOT}/parallel-import"
export_prefix="${BUILD_ROOT}/parallel-prefix"
options=(-DCMAKE_CXX_STANDARD="${STD}" -DCMAKE_PREFIX_PATH="$1")

log "building the intermediate without a provider"
configure_project "${source_dir}" "${producer}" "${options[@]}"
build_project "${producer}"
object=$(<"${producer}/provider-${CONFIG}.txt")
if [[ -e "${object}" ]]; then
    log "ERROR: the default build compiled the unused provider"
    exit 1
fi

log "exporting the intermediate and a shared library with a private provider"
configure_project "${source_dir}" "${producer}" "${options[@]}" -DWITH_SHARED=ON
build_project "${producer}"
if [[ ! -f "${object}" ]]; then
    log "ERROR: the shared library did not build the provider"
    exit 1
fi
install_project "${producer}" --prefix "${export_prefix}"
if ! grep -Fq 'INTERFACE_LINK_LIBRARIES "forge::std"' "${export_prefix}/lib/Consumers.cmake" ||
        grep -Fq parallel_scheduler "${export_prefix}/lib/Consumers.cmake"; then
    log "ERROR: expected only forge::std in the installed interfaces"
    exit 1
fi

log "running both installed libraries in separate executables"
configure_project "${source_dir}" "${consumer}" "${options[@]}" -DCONSUMER_PREFIX="${export_prefix}"
build_project "${consumer}"
run_built_executable "${consumer}" via_shared
run_built_executable "${consumer}/via_static" via_static
if [[ -f "${consumer}/conflict.txt" ]]; then
    log "checking the unsanitized sibling of the UBSan executable"
    if build_project "${consumer}" --target conflict >"${consumer}/conflict.log" 2>&1 ||
            ! grep -Eq 'undefined (reference|symbol).*__ubsan_' "${consumer}/conflict.log"; then
        log "ERROR: expected a UBSan link failure in ${consumer}/conflict.log"
        exit 1
    fi
else
    log "skipping sibling mismatch without a plain GNU or Clang build and system UBSan"
fi

log "rejecting the export of a static library with the private provider"
if configure_project "${source_dir}" "${producer}" "${options[@]}" -DBAD_EXPORT=ON \
        >"${producer}/bad-export.log" 2>&1 ||
        ! grep -Fq 'requires target "forge_std_parallel_scheduler" that is not in any export set' "${producer}/bad-export.log"; then
    log "ERROR: expected a provider export diagnostic in ${producer}/bad-export.log"
    exit 1
fi
