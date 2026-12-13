CXX = c++
CC = cc
CPPFLAGS = -Isrc
CXXFLAGS = -std=c++11 -Wall -Wextra -Werror -pedantic -O2
CFLAGS = -std=c11 -Wall -Wextra -Werror -pedantic -O2
BUILD_DIR = build
UPSTREAM_RGD_DIR = reference/EntryNav2-CarPlay-Cluster/rgd
TEST_BINS = \
	$(BUILD_DIR)/guidance_model_test \
	$(BUILD_DIR)/rgd_client_test \
	$(BUILD_DIR)/acquisition_safety_test \
	$(BUILD_DIR)/f54_adapter_test \
	$(BUILD_DIR)/rgd_f54_end_to_end_test \
	$(BUILD_DIR)/identify_rebuild_test \
	$(BUILD_DIR)/nme_array_owner_test \
	$(BUILD_DIR)/native_worker_test \
	$(BUILD_DIR)/native_session_manager_test \
	$(BUILD_DIR)/guidance_candidate_test \
	$(BUILD_DIR)/carplay_arm32_test \
	$(BUILD_DIR)/hook_call_gate_test \
	$(BUILD_DIR)/carplay_hook_bridge_test \
	$(BUILD_DIR)/entryevo_vmost_test \
	$(BUILD_DIR)/entryevo_guidance_udp_test \
	$(BUILD_DIR)/f54_most_test \
	$(BUILD_DIR)/f54_most_controller_test \
	$(BUILD_DIR)/gear_screen_test \
	$(BUILD_DIR)/f54_most_sink_test \
	$(BUILD_DIR)/test_cinemo_rgd_abi32 \
	$(BUILD_DIR)/test_cinemo_rgd_identification_wire

.PHONY: all test check clean target-toolchain-check reference hud-test

all: $(TEST_BINS)

ZIG ?= ./toolchain/zig-aarch64-macos-0.17.1/zig
TARGET_TRIPLE ?= arm-linux-gnueabihf.2.15

$(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/target:
	mkdir -p $@

$(BUILD_DIR)/target/toolchain_smoke: tests/target_toolchain_smoke.cpp | $(BUILD_DIR)/target
	$(ZIG) c++ -target $(TARGET_TRIPLE) -std=c++11 -Wall -Wextra -Werror -O2 -pthread $< -o $@

target-toolchain-check: $(BUILD_DIR)/target/toolchain_smoke
	file $(BUILD_DIR)/target/toolchain_smoke
	python3 tools/inspect_elf.py $(BUILD_DIR)/target/toolchain_smoke

TARGET_CANDIDATE_SOURCES = src/carplay_preload.cpp src/hook_call_gate.cpp src/carplay_hook_bridge.cpp src/carplay_arm32.cpp src/guidance_candidate.cpp src/native_session_manager.cpp src/native_subscription_pump.cpp src/joinable_native_worker.cpp src/acquisition_session.cpp src/rgd_guidance_adapter.cpp src/guidance_model.cpp src/guidance_datagram.cpp src/entryevo_guidance_udp.cpp src/f54_hud.cpp src/nme_array_owner.cpp src/identify_rgd_builder.cpp
FORWARDER_SOURCES = src/entryevo_guidance_forwarder.cpp src/entryevo_guidance_udp.cpp src/guidance_datagram.cpp src/f54_most_sink.cpp src/f54_most_controller.cpp src/f54_most.cpp src/entryevo_vmost.cpp src/f54_hud.cpp src/acquisition_session.cpp src/guidance_model.cpp src/rgd_guidance_adapter.cpp
PROBE_SOURCES = src/f54_most_probe.cpp src/f54_most_controller.cpp src/f54_most.cpp src/entryevo_vmost.cpp src/f54_hud.cpp src/acquisition_session.cpp src/guidance_model.cpp

$(BUILD_DIR)/target/iap2_rgd.o: $(UPSTREAM_RGD_DIR)/iap2_rgd.c $(UPSTREAM_RGD_DIR)/iap2_rgd.h | $(BUILD_DIR)/target
	$(ZIG) cc -target $(TARGET_TRIPLE) -std=c11 -Wall -Wextra -Werror -pedantic -Os -fPIC -I$(UPSTREAM_RGD_DIR) -c $(UPSTREAM_RGD_DIR)/iap2_rgd.c -o $@

$(BUILD_DIR)/target/libentryevo_guidance.so: $(TARGET_CANDIDATE_SOURCES) $(BUILD_DIR)/target/iap2_rgd.o src/entryevo_guidance.map
	$(ZIG) c++ -target $(TARGET_TRIPLE) -std=c++11 -Wall -Wextra -Werror -pedantic -Os -fPIC -shared -pthread -Isrc -I$(UPSTREAM_RGD_DIR) $(TARGET_CANDIDATE_SOURCES) $(BUILD_DIR)/target/iap2_rgd.o -Wl,--no-undefined -Wl,--version-script=src/entryevo_guidance.map -Wl,-soname,libentryevo_guidance.so -ldl -o $@
	python3 tools/inspect_elf.py --require-preload $@

$(BUILD_DIR)/target/entryevo-guidance-forwarder: $(FORWARDER_SOURCES) $(BUILD_DIR)/target/iap2_rgd.o | $(BUILD_DIR)/target
	$(ZIG) c++ -target $(TARGET_TRIPLE) -std=c++11 -Wall -Wextra -Werror -pedantic -Os -pthread -Isrc -I$(UPSTREAM_RGD_DIR) $(FORWARDER_SOURCES) $(BUILD_DIR)/target/iap2_rgd.o -ldl -o $@
	python3 tools/inspect_elf.py $@

$(BUILD_DIR)/target/f54-most-probe: $(PROBE_SOURCES) | $(BUILD_DIR)/target
	$(ZIG) c++ -target $(TARGET_TRIPLE) -std=c++11 -Wall -Wextra -Werror -pedantic -Os -pthread -Isrc $(PROBE_SOURCES) -ldl -o $@
	python3 tools/inspect_elf.py $@

$(BUILD_DIR)/guidance_model_test: src/guidance_model.cpp src/guidance_model.h tests/guidance_model_test.cpp | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/guidance_model.cpp tests/guidance_model_test.cpp -o $@

$(BUILD_DIR)/rgd_client_test: src/rgd_client.cpp src/rgd_client.h tests/rgd_client_test.cpp | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/rgd_client.cpp tests/rgd_client_test.cpp -o $@

$(BUILD_DIR)/acquisition_safety_test: src/acquisition_session.cpp src/acquisition_session.h src/guidance_datagram.cpp src/guidance_datagram.h tests/acquisition_safety_test.cpp | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/acquisition_session.cpp src/guidance_datagram.cpp tests/acquisition_safety_test.cpp -o $@

$(BUILD_DIR)/f54_adapter_test: src/acquisition_session.cpp src/acquisition_session.h src/guidance_model.cpp src/guidance_model.h src/f54_hud.cpp src/f54_hud.h tests/f54_adapter_test.cpp | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/acquisition_session.cpp src/guidance_model.cpp src/f54_hud.cpp tests/f54_adapter_test.cpp -o $@

$(BUILD_DIR)/iap2_rgd.o: $(UPSTREAM_RGD_DIR)/iap2_rgd.c $(UPSTREAM_RGD_DIR)/iap2_rgd.h | $(BUILD_DIR)
	$(CC) $(CFLAGS) -I$(UPSTREAM_RGD_DIR) -c $(UPSTREAM_RGD_DIR)/iap2_rgd.c -o $@

$(BUILD_DIR)/rgd_f54_end_to_end_test: src/rgd_guidance_adapter.cpp src/rgd_guidance_adapter.h src/acquisition_session.cpp src/guidance_model.cpp src/guidance_datagram.cpp src/f54_hud.cpp tests/rgd_f54_end_to_end_test.cpp $(BUILD_DIR)/iap2_rgd.o | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) -I$(UPSTREAM_RGD_DIR) $(CXXFLAGS) src/rgd_guidance_adapter.cpp src/acquisition_session.cpp src/guidance_model.cpp src/guidance_datagram.cpp src/f54_hud.cpp tests/rgd_f54_end_to_end_test.cpp $(BUILD_DIR)/iap2_rgd.o -o $@

$(BUILD_DIR)/identify_rebuild_test: src/identify_rgd_builder.cpp src/identify_rgd_builder.h tests/identify_rebuild_test.cpp $(BUILD_DIR)/iap2_rgd.o | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) -I$(UPSTREAM_RGD_DIR) $(CXXFLAGS) src/identify_rgd_builder.cpp tests/identify_rebuild_test.cpp $(BUILD_DIR)/iap2_rgd.o -o $@

$(BUILD_DIR)/nme_array_owner_test: src/nme_array_owner.cpp src/nme_array_owner.h src/identify_rgd_builder.cpp src/identify_rgd_builder.h tests/nme_array_owner_test.cpp $(BUILD_DIR)/iap2_rgd.o | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) -I$(UPSTREAM_RGD_DIR) $(CXXFLAGS) src/nme_array_owner.cpp src/identify_rgd_builder.cpp tests/nme_array_owner_test.cpp $(BUILD_DIR)/iap2_rgd.o -o $@

$(BUILD_DIR)/native_worker_test: src/joinable_native_worker.cpp src/joinable_native_worker.h src/native_subscription_pump.cpp src/native_subscription_pump.h src/acquisition_session.cpp src/acquisition_session.h tests/native_worker_test.cpp | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/joinable_native_worker.cpp src/native_subscription_pump.cpp src/acquisition_session.cpp tests/native_worker_test.cpp -pthread -o $@

$(BUILD_DIR)/native_session_manager_test: src/native_session_manager.cpp src/native_session_manager.h src/native_subscription_pump.cpp src/native_subscription_pump.h src/acquisition_session.cpp src/acquisition_session.h tests/native_session_manager_test.cpp | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/native_session_manager.cpp src/native_subscription_pump.cpp src/acquisition_session.cpp tests/native_session_manager_test.cpp -pthread -o $@

$(BUILD_DIR)/guidance_candidate_test: src/guidance_candidate.cpp src/guidance_candidate.h src/native_session_manager.cpp src/native_session_manager.h src/native_subscription_pump.cpp src/native_subscription_pump.h src/joinable_native_worker.cpp src/joinable_native_worker.h src/acquisition_session.cpp src/acquisition_session.h src/rgd_guidance_adapter.cpp src/rgd_guidance_adapter.h src/guidance_model.cpp src/guidance_model.h src/guidance_datagram.cpp src/guidance_datagram.h src/f54_hud.cpp src/f54_hud.h src/nme_array_owner.cpp src/nme_array_owner.h src/identify_rgd_builder.cpp src/identify_rgd_builder.h tests/guidance_candidate_test.cpp $(BUILD_DIR)/iap2_rgd.o | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) -I$(UPSTREAM_RGD_DIR) $(CXXFLAGS) src/guidance_candidate.cpp src/native_session_manager.cpp src/native_subscription_pump.cpp src/joinable_native_worker.cpp src/acquisition_session.cpp src/rgd_guidance_adapter.cpp src/guidance_model.cpp src/guidance_datagram.cpp src/f54_hud.cpp src/nme_array_owner.cpp src/identify_rgd_builder.cpp tests/guidance_candidate_test.cpp $(BUILD_DIR)/iap2_rgd.o -pthread -o $@

$(BUILD_DIR)/carplay_arm32_test: src/carplay_arm32.cpp src/carplay_arm32.h src/nme_array_owner.cpp src/nme_array_owner.h src/identify_rgd_builder.cpp src/identify_rgd_builder.h tests/carplay_arm32_test.cpp $(BUILD_DIR)/iap2_rgd.o | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) -I$(UPSTREAM_RGD_DIR) $(CXXFLAGS) src/carplay_arm32.cpp src/nme_array_owner.cpp src/identify_rgd_builder.cpp tests/carplay_arm32_test.cpp $(BUILD_DIR)/iap2_rgd.o -o $@

$(BUILD_DIR)/hook_call_gate_test: src/hook_call_gate.cpp src/hook_call_gate.h tests/hook_call_gate_test.cpp | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/hook_call_gate.cpp tests/hook_call_gate_test.cpp -pthread -o $@

$(BUILD_DIR)/carplay_hook_bridge_test: src/carplay_hook_bridge.cpp src/carplay_hook_bridge.h src/carplay_arm32.cpp src/guidance_candidate.cpp src/native_session_manager.cpp src/native_subscription_pump.cpp src/joinable_native_worker.cpp src/acquisition_session.cpp src/rgd_guidance_adapter.cpp src/guidance_model.cpp src/guidance_datagram.cpp src/f54_hud.cpp src/nme_array_owner.cpp src/identify_rgd_builder.cpp tests/carplay_hook_bridge_test.cpp $(BUILD_DIR)/iap2_rgd.o | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) -I$(UPSTREAM_RGD_DIR) $(CXXFLAGS) src/carplay_hook_bridge.cpp src/carplay_arm32.cpp src/guidance_candidate.cpp src/native_session_manager.cpp src/native_subscription_pump.cpp src/joinable_native_worker.cpp src/acquisition_session.cpp src/rgd_guidance_adapter.cpp src/guidance_model.cpp src/guidance_datagram.cpp src/f54_hud.cpp src/nme_array_owner.cpp src/identify_rgd_builder.cpp tests/carplay_hook_bridge_test.cpp $(BUILD_DIR)/iap2_rgd.o -pthread -o $@

MOST_HOST_SOURCES = src/f54_most_sink.cpp src/f54_most_controller.cpp src/f54_most.cpp src/f54_hud.cpp src/acquisition_session.cpp src/guidance_model.cpp

$(BUILD_DIR)/libfake_vmostclient.so: tests/fake_entryevo_vmostclient.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -fPIC -shared $< -o $@

$(BUILD_DIR)/entryevo_vmost_test: src/entryevo_vmost.cpp src/entryevo_vmost.h tests/entryevo_vmost_test.cpp $(BUILD_DIR)/libfake_vmostclient.so | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/entryevo_vmost.cpp tests/entryevo_vmost_test.cpp -ldl -pthread -o $@

$(BUILD_DIR)/entryevo_guidance_udp_test: src/entryevo_guidance_udp.cpp src/guidance_datagram.cpp src/f54_hud.cpp src/acquisition_session.cpp src/guidance_model.cpp tests/entryevo_guidance_udp_test.cpp | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/entryevo_guidance_udp.cpp src/guidance_datagram.cpp src/f54_hud.cpp src/acquisition_session.cpp src/guidance_model.cpp tests/entryevo_guidance_udp_test.cpp -o $@

$(BUILD_DIR)/f54_most_test: src/f54_most.cpp src/f54_most.h src/f54_hud.cpp src/acquisition_session.cpp src/guidance_model.cpp tests/f54_most_test.cpp | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/f54_most.cpp src/f54_hud.cpp src/acquisition_session.cpp src/guidance_model.cpp tests/f54_most_test.cpp -o $@

$(BUILD_DIR)/gear_screen_test: $(MOST_HOST_SOURCES) tests/gear_screen_test.cpp | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/f54_most_controller.cpp src/f54_most.cpp src/f54_hud.cpp src/acquisition_session.cpp src/guidance_model.cpp tests/gear_screen_test.cpp -o $@

$(BUILD_DIR)/f54_most_controller_test: $(MOST_HOST_SOURCES) tests/f54_most_controller_test.cpp | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) src/f54_most_controller.cpp src/f54_most.cpp src/f54_hud.cpp src/acquisition_session.cpp src/guidance_model.cpp tests/f54_most_controller_test.cpp -o $@

$(BUILD_DIR)/f54_most_sink_test: $(MOST_HOST_SOURCES) tests/f54_most_sink_test.cpp | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(MOST_HOST_SOURCES) tests/f54_most_sink_test.cpp -pthread -o $@

$(BUILD_DIR)/test_cinemo_rgd_abi32: abi/cinemo_rgd_abi32_model.h tests/test_cinemo_rgd_abi32.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -Iabi tests/test_cinemo_rgd_abi32.c -o $@

$(BUILD_DIR)/test_cinemo_rgd_identification_wire: abi/cinemo_rgd_identification_wire_model.h tests/test_cinemo_rgd_identification_wire.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) -Iabi tests/test_cinemo_rgd_identification_wire.c -o $@

test: $(TEST_BINS)
	@for test_bin in $(TEST_BINS); do ./$$test_bin || exit $$?; done
	python3 -m unittest tests/test_redact_survey.py
	python3 -m unittest tests/test_rgd_identification_preflight.py
	python3 -m unittest tests/test_rgd_log_identification.py
	python3 -m unittest tests/test_rgd_log_metapool.py
	python3 -m unittest tests/test_extract_elf32_resource.py
	python3 -m unittest tests/test_candidate_package.py
	python3 -m unittest tests/test_candidate_deploy.py

check: test
	sh -n tools/entryevo_readonly_survey.sh
	sh -n tools/entryevo_oem_nav_survey.sh
	sh -n tools/entryevo_rgd_preflight_survey.sh
	sh -n tools/entryevo_rgd_identification_survey.sh
	sh -n tools/entryevo_rgd_metapool_log_survey.sh
	sh -n tools/collect_survey_macos.sh
	sh -n tools/collect_analysis_macos.sh
	sh -n tools/collect_cinemo_core_macos.sh
	sh -n tools/collect_rgd_preflight_macos.sh
	sh -n tools/collect_rgd_identification_macos.sh
	sh -n tools/collect_rgd_identification_live_macos.sh
	sh -n tools/collect_rgd_metapool_log_macos.sh
	sh -n dist/entryevo-guidance-candidate/deploy.sh
	sh -n dist/entryevo-guidance-candidate/service-control.sh
	sh -n dist/entryevo-guidance-candidate/activate.sh
	sh -n dist/entryevo-guidance-candidate/rollback.sh
	sh -n dist/entryevo-guidance-candidate/status.sh
	sh -n dist/entryevo-guidance-candidate/mark-pass.sh
	sh -n dist/entryevo-guidance-candidate/resume-hud.sh
	python3 tools/integration_fingerprint.py --check
	python3 tools/check_survey_readonly.py

clean:
	rm -rf $(BUILD_DIR)

# Round-14 probe modes (registry / vehicle / timing / palette) against a fake HUD.
probe-measure-test: | $(BUILD_DIR)
	$(CC) $(CFLAGS) -fPIC -shared tests/fake_hud_vmostclient.c -o $(BUILD_DIR)/libfake_hud_vmostclient.so
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -Isrc $(PROBE_SOURCES) -ldl -pthread -o $(BUILD_DIR)/f54-most-probe-host
	python3 tests/test_probe_measure.py

# Gear screen fuzz: random guidance / gear / factory / refusal / silent-HUD events; the controller must never fail.
# args: seeds allow_refuse allow_foreign allow_silent. (tests/guidance_diff_fuzz.cpp prints a trace to compare
# against a build of the pre-gear controller: gear disabled must stay byte-identical.)
gear-fuzz: | $(BUILD_DIR)
	$(CXX) $(CPPFLAGS) -std=c++11 -O1 src/f54_most_controller.cpp src/f54_most.cpp src/f54_hud.cpp src/acquisition_session.cpp src/guidance_model.cpp tests/gear_fuzz.cpp -o $(BUILD_DIR)/gear_fuzz
	$(BUILD_DIR)/gear_fuzz 1000 1 1 1 | tail -n 1 | grep "failed=0 " 

# The iAP2 route-guidance parser the forwarder is built with (nivanikov, PolyForm Noncommercial 1.0.0; see
# THIRD_PARTY_NOTICES.md). Not kept in this repository: fetched at the reviewed commit.
reference:
	[ -d reference/EntryNav2-CarPlay-Cluster ] || git clone https://github.com/nivanikov/EntryNav2-CarPlay-Cluster reference/EntryNav2-CarPlay-Cluster
	git -C reference/EntryNav2-CarPlay-Cluster checkout -q ffee205de7e48e8f72d490932660980b35f077a2

# Everything the HUD screens are checked with on the host. ("make test" also runs the packaging tests of the CarPlay
# preload candidate this repository started from; they need files that were never part of it.)
hud-test: $(TEST_BINS) probe-measure-test gear-fuzz
	@for test_bin in $(TEST_BINS); do ./$$test_bin || exit $$?; done
