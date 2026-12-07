// Run on esp-emu with the real IDF, CHIP TLV decoder, adapters and manager.
#include <cinttypes>
#include "esp_check.h"
#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "esp_timer.h"
#include "fabric_automation.h"
#ifdef FABRIC_MCP_HEAP_PROFILE
#include "mcp_heap.h"
#endif
#include "esp_event.h"
#include "esp_netif_sntp.h"
#include "esp_netif.h"
#include "nvs_flash.h"
#include <app-common/zap-generated/cluster-objects.h>
#include <app/data-model/List.h>
#include <atomic>
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <sys/time.h>
#include "../examples/demo/main/json_memory.h"
#include "core/core.h" // Stopped Core fixture.
#include "manager/manager.h"
#include "manager/properties.h"
#include "private/json.h"
#include "private/lock_guard.h"
#include "private/utf8.h"

namespace {
constexpr uint64_t node = 41;
constexpr uint16_t endpoint = 1;
constexpr uint32_t pressure = 0x0403;

void test_core_membership_storage()
{
    fabric_core fixture{};
    uint64_t stored[2]{};
    fixture.config.max_nodes = 2;
    fixture.node_ids = stored;
    ESP_ERROR_CHECK(nvs_open("core_test", NVS_READWRITE, &fixture.nvs));
    // Existing firmware writes a packed array of uint64_t under this key.
    const uint64_t previous[] = {17, UINT64_C(0x100000002)};
    ESP_ERROR_CHECK(nvs_set_blob(fixture.nvs, "nodes", previous, sizeof(previous)));
    ESP_ERROR_CHECK(nvs_commit(fixture.nvs));
    ESP_ERROR_CHECK(core::store::load(&fixture));
    assert(fixture.node_count == 2 && !memcmp(stored, previous, sizeof(previous)));
    stored[0] = stored[1];
    --fixture.node_count;
    ESP_ERROR_CHECK(core::store::save_nodes(&fixture));
    size_t size = sizeof(stored);
    ESP_ERROR_CHECK(nvs_get_blob(fixture.nvs, "nodes", stored, &size));
    assert(size == sizeof(uint64_t) && stored[0] == previous[1]);
    fixture.node_count = 0;
    ESP_ERROR_CHECK(core::store::save_nodes(&fixture));
    assert(nvs_get_blob(fixture.nvs, "nodes", nullptr, &size) == ESP_ERR_NVS_NOT_FOUND);
    nvs_close(fixture.nvs);
}

void test_rvc_mode_tags()
{
    namespace Rvc = chip::app::Clusters::RvcRunMode;
    Rvc::Structs::ModeTagStruct::Type tags[4]{};
    tags[0].value = static_cast<uint16_t>(Rvc::ModeTag::kCleaning); // Same value as RvcCleanMode::kVacuum.
    tags[1].value = static_cast<uint16_t>(Rvc::ModeTag::kQuiet);
    tags[2].value = 0x1234;
    tags[3].value = 0x4001;
    tags[3].mfgCode.SetValue(static_cast<chip::VendorId>(0xfff1));
    Rvc::Structs::ModeOptionStruct::Type options[] = {
        {.label = chip::CharSpan::fromCharString("Vendor preset"), .mode = 73, .modeTags = {tags, 4}},
        {.label = chip::CharSpan::fromCharString("Cleaning"), .mode = 74, .modeTags = {}},
    };
    uint8_t bytes[160];
    chip::TLV::TLVWriter writer;
    writer.Init(bytes);
    assert(chip::app::DataModel::Encode(writer, chip::TLV::AnonymousTag(), chip::app::DataModel::List(options)) ==
           CHIP_NO_ERROR);
    assert(writer.Finalize() == CHIP_NO_ERROR);
    for (auto id : {0x54, 0x55}) {
        const auto *adapter = data_model::cluster_at(data_model::cluster_index(id));
        data_model::cluster_state state{};
        chip::TLV::TLVReader reader;
        reader.Init(bytes, writer.GetLengthWritten());
        assert(adapter && reader.Next() == CHIP_NO_ERROR);
        assert(adapter->decode_attribute(0, reader, &state) == CHIP_NO_ERROR);
        cJSON *properties = cJSON_CreateObject(), *actions = cJSON_CreateObject();
        assert(properties && actions);
        ESP_ERROR_CHECK(data_model::json::encode_cluster(*adapter, state, properties, actions));
        const auto *choices = cJSON_GetObjectItem(cJSON_GetObjectItem(properties, "mode"), "enum");
        const auto *arguments = cJSON_GetObjectItem(cJSON_GetObjectItem(actions, "set_mode"), "arguments");
        assert(cJSON_Compare(choices, cJSON_GetObjectItem(cJSON_GetObjectItem(arguments, "mode"), "enum"), true));
        const auto *choice = cJSON_GetArrayItem(choices, 0);
        assert(cJSON_GetObjectItem(choice, "value")->valueint == 73);
        assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(choice, "label")), "Vendor preset"));
        const auto *reported = cJSON_GetObjectItem(choice, "tags");
        const char *expected[] = {id == 0x54 ? "cleaning" : "vacuum", "quiet", "0x1234", "0xfff1:0x4001"};
        assert(cJSON_GetArraySize(reported) == 4);
        for (int32_t i = 0; i < 4; ++i) {
            assert(!strcmp(cJSON_GetStringValue(cJSON_GetArrayItem(reported, i)), expected[i]));
        }
        reported = cJSON_GetObjectItem(cJSON_GetArrayItem(choices, 1), "tags");
        assert(cJSON_IsArray(reported) && !cJSON_GetArraySize(reported));
        cJSON_Delete(actions);
        cJSON_Delete(properties);
    }
    ESP_LOGI("contract", "PASS: RVC mode tags");
}

void emit(fabric_runtime *manager, uint32_t cluster, uint32_t attribute, bool list, int16_t value,
          uint16_t endpoint_id = endpoint, uint64_t node_id = node)
{
    uint8_t bytes[32];
    chip::TLV::TLVWriter writer;
    writer.Init(bytes);
    if (list) {
        chip::TLV::TLVType outer;
        assert(writer.StartContainer(chip::TLV::AnonymousTag(), chip::TLV::kTLVType_Array, outer) == CHIP_NO_ERROR);
        if (value == -1) { // An endpoint advertising only an unregistered server.
            assert(writer.Put(chip::TLV::AnonymousTag(), uint32_t(0xffff1234)) == CHIP_NO_ERROR);
        } else {
            assert(writer.Put(chip::TLV::AnonymousTag(), pressure) == CHIP_NO_ERROR);
            assert(writer.Put(chip::TLV::AnonymousTag(), uint32_t(0x45)) == CHIP_NO_ERROR);
            assert(writer.Put(chip::TLV::AnonymousTag(), uint32_t(0x402)) == CHIP_NO_ERROR);
            assert(writer.Put(chip::TLV::AnonymousTag(), uint32_t(0x201)) == CHIP_NO_ERROR);
        }
        assert(writer.EndContainer(outer) == CHIP_NO_ERROR);
    } else if (cluster == 0x201 && attribute == 0x1c) {
        assert(writer.Put(chip::TLV::AnonymousTag(), uint8_t(value)) == CHIP_NO_ERROR);
    } else if (cluster == 0x45) {
        assert(writer.PutBoolean(chip::TLV::AnonymousTag(), value != 0) == CHIP_NO_ERROR);
    } else {
        assert(writer.Put(chip::TLV::AnonymousTag(), value) == CHIP_NO_ERROR);
    }
    assert(writer.Finalize() == CHIP_NO_ERROR);
    chip::TLV::TLVReader reader;
    reader.Init(bytes, writer.GetLengthWritten());
    assert(reader.Next() == CHIP_NO_ERROR);
    core::listener::attribute_report report = {{{node_id, endpoint_id}, cluster, attribute}, &reader, CHIP_NO_ERROR};
    data_model::attribute_reported(nullptr, &report, manager);
}
void report_list(fabric_runtime &manager, uint32_t cluster, uint32_t attr, std::span<const uint32_t> ids)
{
    uint8_t bytes[256];
    chip::TLV::TLVWriter writer;
    writer.Init(bytes);
    assert(chip::app::DataModel::Encode(writer, chip::TLV::AnonymousTag(),
               chip::app::DataModel::List<const uint32_t>(ids.data(), ids.size())) == CHIP_NO_ERROR);
    assert(writer.Finalize() == CHIP_NO_ERROR);
    chip::TLV::TLVReader reader;
    reader.Init(bytes, writer.GetLengthWritten());
    assert(reader.Next() == CHIP_NO_ERROR);
    core::listener::attribute_report input = {{{node, endpoint}, cluster, attr}, &reader, CHIP_NO_ERROR};
    data_model::attribute_reported(nullptr, &input, &manager);
}
void report_name(fabric_runtime &manager, const char *name)
{
    using Tag = chip::app::Clusters::Descriptor::Structs::SemanticTagStruct::Type;
    const Tag tags[] = {{.label = chip::MakeOptional(chip::app::DataModel::Nullable<chip::CharSpan>(
                             chip::CharSpan::fromCharString(name)))}};
    uint8_t bytes[80];
    chip::TLV::TLVWriter writer;
    writer.Init(bytes);
    assert(chip::app::DataModel::Encode(writer, chip::TLV::AnonymousTag(), chip::app::DataModel::List(tags)) == CHIP_NO_ERROR);
    assert(writer.Finalize() == CHIP_NO_ERROR);
    chip::TLV::TLVReader reader;
    reader.Init(bytes, writer.GetLengthWritten());
    assert(reader.Next() == CHIP_NO_ERROR);
    core::listener::attribute_report input = {{{node, endpoint}, 0x001d, 4}, &reader, CHIP_NO_ERROR};
    data_model::attribute_reported(nullptr, &input, &manager);
}
void update(fabric_runtime *manager, int16_t value, bool initial = false, esp_err_t outcome = ESP_OK)
{
    data_model::report_begin(nullptr, node, initial, manager);
    if (initial) {
        emit(manager, 0x001d, 1, true, 0); // Descriptor.ServerList
        emit(manager, 0x45, 0, false, 0);
        emit(manager, 0x402, 0, false, 2151);
        emit(manager, 0x201, 0, false, 2151);
        emit(manager, 0x201, 0x12, false, 2000);
        emit(manager, 0x201, 0x1c, false, 4); // heat
        emit(manager, 0x201, 0x15, false, 500);
    }
    emit(manager, pressure, 0, false, value);
    data_model::report_end(nullptr, node, outcome, manager);
}

// Start with two siblings on the old node and one live endpoint on a retained node.
void test_directory_reconciliation(fabric_runtime *manager)
{
    constexpr uint64_t retained = node + 1;
    data_model::report_begin(nullptr, retained, true, manager);
    emit(manager, 0x001d, 1, true, 0, endpoint, retained);
    emit(manager, pressure, 0, false, 1020, endpoint, retained);
    emit(manager, 0x001d, 1, true, -1, endpoint + 1, retained);
    ESP_ERROR_CHECK(data_model::report_end(nullptr, retained, ESP_OK, manager));
    auto &set = manager->set;
    assert(set.device_count == 3 && set.devices[2].node_id == retained);
    const auto id = set.devices[2].id;
    const auto next = manager->next_device_id;
    ESP_ERROR_CHECK(fabric_device_identity_set(manager, id, "Keep", "Office"));
    uint64_t nodes[] = {node, retained, UINT64_C(0x123456789abcdef0)};
    fabric_core membership_core{};
    manager->core = &membership_core;
    manager->core->node_ids = nodes;
    manager->core->node_count = std::size(nodes);
    char *mapping = nullptr;
    ESP_ERROR_CHECK(fabric_matter_node_list(manager, &mapping));
    char expected[200];
    snprintf(expected, sizeof(expected), "[{\"matter_node_id\":\"0x29\",\"device_ids\":[%" PRIu32 ",%" PRIu32 "]},"
             "{\"matter_node_id\":\"0x2a\",\"device_ids\":[%" PRIu32 "]},"
             "{\"matter_node_id\":\"0x123456789abcdef0\",\"device_ids\":[]}]",
             set.devices[0].id, set.devices[1].id, id);
    assert(!strcmp(mapping, expected));
    fabric_json_free(mapping);
    bool completed = false;
    assert(fabric_matter_node_remove(manager, 0x99, [](void *ctx, esp_err_t) { *static_cast<bool *>(ctx) = true; },
                                    &completed) == ESP_ERR_NOT_FOUND && !completed);
    manager->core = nullptr;
    const uint64_t membership[] = {retained};
    const auto nvs = manager->nvs;
    manager->nvs = 0;
    assert(data_model::node_set_changed(membership, manager) == ESP_ERR_NVS_INVALID_HANDLE);
    assert(set.device_count == 1 && set.devices[0].id == id && set.devices[0].first_endpoint == 0);
    assert(set.endpoint_count == 1 && set.endpoints[0].device_index == 0 && set.endpoints[0].first_cluster == 0);
    fabric_property_path_t path = {
        .device = id, .endpoint = endpoint, .cluster = "pressure_measurement", .property = "pressure_hpa"};
    cJSON *property = nullptr;
    ESP_ERROR_CHECK(fabric_device_property_read(manager, &path, &property));
    assert(cJSON_GetNumberValue(cJSON_GetObjectItem(property, "value")) == 1020);
    cJSON_Delete(property);
    manager->nvs = nvs;
    // If power is lost before the retry, the old blob is still valid. Startup must prune it too.
    data_model::model::free(&set);
    ESP_ERROR_CHECK(data_model::store::load(manager, &set.devices, &set.device_count));
    assert(set.device_count == 3 && reinterpret_cast<uintptr_t>(set.devices) % alignof(data_model::device) == 0);
    manager->identity_save_pending = false;
    manager->nvs = 0;
    assert(data_model::node_set_changed(membership, manager) == ESP_ERR_NVS_INVALID_HANDLE);
    assert(set.device_count == 1 && !strcmp(set.devices[0].name, "Keep"));
    manager->nvs = nvs;
    ESP_ERROR_CHECK(data_model::node_set_changed(membership, manager)); // Retry with membership unchanged.
    data_model::model::free(&set);
    ESP_ERROR_CHECK(data_model::store::load(manager, &set.devices, &set.device_count));
    assert(set.device_count == 1 && set.devices[0].id == id && !strcmp(set.devices[0].room, "Office") &&
           manager->next_device_id == next);
    ESP_ERROR_CHECK(data_model::node_set_changed({}, manager));
    assert(!set.device_count && manager->next_device_id == next);
}

#if CONFIG_FABRIC_AUTOMATION
static std::atomic<int32_t> fail_after{-1};
static SemaphoreHandle_t allocation_failed;
static void *test_json_alloc(size_t bytes)
{
    if (fail_after.load() >= 0 && !strcmp(pcTaskGetName(nullptr), "fabric_rules") && fail_after.fetch_sub(1) == 0) {
        xSemaphoreGive(allocation_failed);
        return nullptr;
    }
    return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
// Hold an accepted command at the adapter boundary. No hardware timing assumptions: the test decides
// when submission returns and when the old reply arrives, including an inline callback.
fabric_automation_rule_version_t versions[2]{};
esp_err_t write_rule(fabric_automation_handle_t service, uint32_t fixture, const char *body, char *msg, size_t size)
{
    auto &version = versions[fixture - 1];
    fabric_automation_rule_version_t saved{};
    esp_err_t err = !body ? fabric_automation_rule_remove(service, version)
        : version.id ? fabric_automation_rule_update(service, version, body, &saved, msg, size)
                     : fabric_automation_rule_create(service, body, &saved, msg, size);
    if (err == ESP_OK) {
        version = body ? saved : fabric_automation_rule_version_t{};
    }
    return err;
}
void test_inflight_edit(fabric_runtime *manager, fabric_automation_handle_t automation, uint32_t device,
                        SemaphoreHandle_t fired)
{
    static SemaphoreHandle_t entered, release;
    entered = xSemaphoreCreateBinary();
    release = xSemaphoreCreateBinary();
    assert(entered && release);
    data_model::cluster *target = nullptr;
    for (size_t i = 0; i < manager->set.cluster_count; ++i) {
        if (manager->set.clusters[i].adapter->cluster_id == 0x402) {
            target = &manager->set.clusters[i];
        }
    }
    assert(target);
    auto *original = target->adapter;
    auto adapter = *original;
    adapter.invoke_action = [](fabric_core_handle_t, uint64_t, uint16_t, const data_model::cluster_state *,
                               const char *, const cJSON *, fabric_completion_cb_t done, void *ctx) -> esp_err_t {
        xSemaphoreGive(entered);
        assert(xSemaphoreTake(release, pdMS_TO_TICKS(3000)) == pdTRUE);
        done(ctx, ESP_OK);
        return ESP_OK;
    };
    {
        fabric::lock_guard lock(manager->state_mutex);
        target->adapter = &adapter;
    }
    const auto save = [&](uint32_t slot, const char *title, const char *source) {
        char definition[512], diagnostic[120];
        snprintf(
            definition, sizeof(definition),
            R"({"enabled":true,"title":"%s","when":{"device":%ju,"endpoint":1,"cluster":"pressure_measurement","property":"pressure_hpa"},"source":"%s"})",
            title, static_cast<uintmax_t>(device), source);
        ESP_ERROR_CHECK(write_rule(automation, slot, definition, diagnostic, sizeof(diagnostic)));
    };
    const auto observed = [&](const char *needle) {
        for (int32_t i = 0; i < 100; ++i) {
            char *traces = nullptr;
            ESP_ERROR_CHECK(fabric_automation_trace_list(automation, &traces));
            bool found = strstr(traces, needle);
            fabric_json_free(traces);
            if (found) {
                return true;
            }
            vTaskDelay(1);
        }
        return false;
    };
    char source[192];
    snprintf(source, sizeof(source),
             "matter.invoke_action(%" PRIu32 ",1,'temperature_measurement','hold',{}); automation.call('record',{})",
             device);
    save(1, "held submission", source);
    save(2, "evaluation barrier", "automation.skip('sample',event.current)");
    vTaskDelay(pdMS_TO_TICKS(60));
    update(manager, 1120);
    assert(xSemaphoreTake(entered, pdMS_TO_TICKS(500)) == pdTRUE);
    update(manager, 1121);
    assert(observed("sample: observed 1121")); // Evaluation progressed while submission was stalled.
    save(1, "replacement", "automation.call('record',{})");
    assert(observed("rule replaced"));
    update(manager, 1122);
    assert(observed("sample: observed 1122")); // Old run still owns its claimed command, even after edit.
    xSemaphoreGive(release);
    assert(xSemaphoreTake(fired, pdMS_TO_TICKS(120)) == pdFALSE);
    update(manager, 1123);
    assert(xSemaphoreTake(fired, pdMS_TO_TICKS(500)) == pdTRUE);
    assert(observed("replacement"));
    {
        fabric::lock_guard lock(manager->state_mutex);
        target->adapter = original;
    }
    vSemaphoreDelete(entered);
    vSemaphoreDelete(release);
}
#endif
} // namespace

extern "C" void app_main()
{
    demo_init_json_memory();
    test_rvc_mode_tags();
    {
        const auto *battery = data_model::cluster_at(data_model::cluster_index(0x2f));
        data_model::cluster_state state{};
        for (bool missing : {false, true, false}) {
            uint8_t bytes[8];
            chip::TLV::TLVWriter writer;
            writer.Init(bytes);
            assert((missing ? writer.PutNull(chip::TLV::AnonymousTag())
                            : writer.Put(chip::TLV::AnonymousTag(), uint8_t{171})) == CHIP_NO_ERROR);
            assert(writer.Finalize() == CHIP_NO_ERROR);
            chip::TLV::TLVReader reader;
            reader.Init(bytes, writer.GetLengthWritten());
            assert(reader.Next() == CHIP_NO_ERROR && battery->decode_attribute(0x0c, reader, &state) == CHIP_NO_ERROR);
            const auto v = battery->property(state, 0);
            assert(missing ? v.type == data_model::property_type::unknown
                           : v.type == data_model::property_type::number && v.number == 85.5);
        }
    }
    char label[4];
    assert(!fabric_utf8_copy(label, sizeof(label), "光") && !strcmp(label, "光"));
    assert(fabric_utf8_copy(label, sizeof(label), "a光") && !strcmp(label, "a"));
    // Grow mid-document while encoding an escaped string, without losing the preceding fields.
    fabric_json_output_t output;
    fabric_json_begin(&output, 8);
    fabric_json_raw(&output, "[7,");
    const char *quoted_label = "quote \" / slash \\ / newline\n / 光";
    fabric_json_string(&output, quoted_label);
    fabric_json_raw(&output, "]");
    cJSON *decoded = cJSON_ParseWithOpts(output.data, nullptr, true);
    assert(decoded && cJSON_GetArraySize(decoded) == 2 && cJSON_GetArrayItem(decoded, 0)->valueint == 7 &&
           !strcmp(cJSON_GetStringValue(cJSON_GetArrayItem(decoded, 1)), quoted_label));
    cJSON_Delete(decoded);
    cJSON_free(output.data);
    cJSON *probe = cJSON_CreateString("external");
    char *printed = cJSON_PrintUnformatted(probe);
    assert(probe && esp_ptr_external_ram(probe) && esp_ptr_external_ram(probe->valuestring) &&
           esp_ptr_external_ram(printed));
    cJSON_free(printed);
    cJSON_Delete(probe);
    ESP_ERROR_CHECK(nvs_flash_init());
    test_core_membership_storage();
    static fabric_runtime manager = {}; // The configurable activity ring must not consume the main task stack.
    manager.state_mutex = xSemaphoreCreateMutex();
    assert(manager.state_mutex);
    manager.next_device_id = 1;
    ESP_ERROR_CHECK(nvs_open("fabric_test", NVS_READWRITE, &manager.nvs));
    update(&manager, 1013, true);
    assert(manager.set.device_count == 1);
    auto id = manager.set.devices[0].id;
    fabric_property_path_t p = {
        .device = id, .endpoint = 1, .cluster = "pressure_measurement", .property = "pressure_hpa"};
    auto value = [&]() {
        cJSON *d = nullptr;
        ESP_ERROR_CHECK(fabric_device_property_read(&manager, &p, &d));
        auto v = cJSON_GetObjectItemCaseSensitive(d, "value")->valueint;
        cJSON_Delete(d);
        return v;
    };
    assert(value() == 1013);
    // An empty, valid SupportedModes list still needs a JSON array. Fail its allocation after a good pressure reading.
    for (bool initial : {false, true}) {
        data_model::report_begin(nullptr, node, initial, &manager);
        emit(&manager, pressure, 0, false, 900);
        cJSON_Hooks fail_json = {.malloc_fn = [](size_t) -> void * { return nullptr; }, .free_fn = heap_caps_free};
        cJSON_InitHooks(&fail_json);
        report_list(manager, 0x54, 0, {});
        demo_init_json_memory();
        assert(data_model::report_end(nullptr, node, ESP_OK, &manager) != ESP_OK && value() == 1013);
    }
    constexpr uint32_t cap = CONFIG_FABRIC_MANAGER_MAX_CLUSTERS_PER_ENDPOINT;
    if (cap < data_model::cluster_count()) {
        uint32_t ids[cap + 1];
        for (uint32_t i = 0; i <= cap; ++i) {
            ids[i] = data_model::cluster_at(i)->cluster_id;
        }
        data_model::report_begin(nullptr, node, true, &manager);
        report_list(manager, 0x1d, 1, ids); // No cluster readings are needed to exceed the limit.
        assert(data_model::report_end(nullptr, node, ESP_OK, &manager) == ESP_ERR_INVALID_SIZE && value() == 1013);
        ESP_LOGI("contract", "PASS: ServerList cap %" PRIu32 " without cluster readings", cap);
    }
    // Mode and limits alone neither advertise nor authorize the cooling setpoint.
    data_model::report_begin(nullptr, node, false, &manager);
    emit(&manager, 0x201, 0x17, false, 1600);
    emit(&manager, 0x201, 0x18, false, 3000);
    ESP_ERROR_CHECK(data_model::report_end(nullptr, node, ESP_OK, &manager));
    fabric_core stopped_core{};
    manager.core = &stopped_core;
    assert(fabric_device_action_invoke(&manager, id, endpoint, "thermostat", "set_cooling_setpoint",
               R"({"temperature_c":20})", nullptr, nullptr) == ESP_ERR_NOT_SUPPORTED);
    manager.core = nullptr;
    // Exact reads, device JSON and rules agree on one normalized temperature.
    {
        fabric_property_path_t temp = {.device = id, .endpoint = endpoint, .cluster = "thermostat", .property = "local_temperature_c"};
        const fabric_property_path_t *input[] = {&temp};
        cJSON *exact = nullptr, *scalar = nullptr;
        ESP_ERROR_CHECK(fabric_device_property_read(&manager, &temp, &exact));
        ESP_ERROR_CHECK(manager_read_values(&manager, input, 1, &scalar, nullptr));
        assert(cJSON_GetNumberValue(scalar) == 21.5 && cJSON_Compare(cJSON_GetObjectItem(exact, "value"), scalar, true));
        cJSON_Delete(scalar);
        char *doc = nullptr;
        ESP_ERROR_CHECK(fabric_device_read(&manager, id, &doc));
        cJSON *detail = cJSON_Parse(doc);
        fabric_json_free(doc);
        const cJSON *fields = detail;
        for (auto key : {"endpoints", "1", "clusters", "thermostat", "properties"}) {
            fields = cJSON_GetObjectItem(fields, key);
        }
        assert(cJSON_Compare(cJSON_GetObjectItem(fields, temp.property), exact, true));
        cJSON_Delete(detail);
        cJSON_Delete(exact);
        const fabric_property_path_t missing = {id, endpoint, "thermostat", "cooling_setpoint_c"};
        assert(fabric_device_property_read(&manager, &missing, &exact) == ESP_ERR_NOT_FOUND && !exact);
    }
    struct observed_t {
        uint32_t views, calls;
        uint32_t devices;
    } observed = {};
    auto &changes = observed.devices;
    auto signal = [](void *ctx, uint32_t views, uint32_t mask) {
        auto *o = static_cast<observed_t *>(ctx);
        ++o->calls;
        o->views |= views;
        o->devices |= mask;
    };
    ESP_ERROR_CHECK(fabric_listener_add(&manager, signal, &observed));
    auto named_report = [&](int16_t pressure_hpa, esp_err_t result) {
        data_model::report_begin(nullptr, node, false, &manager);
        emit(&manager, 0x001d, 1, false, 7); // A malformed ServerList is irrelevant outside discovery.
        report_name(manager, "Entry");
        report_name(manager, "Hall"); // Last valid TagList wins.
        emit(&manager, pressure, 0, false, pressure_hpa);
        assert(value() == 1013 && strcmp(manager.set.endpoints[0].name, "Hall"));
        assert(data_model::report_end(nullptr, node, result, &manager) == result);
    };
    named_report(900, ESP_FAIL);
    assert(!changes && value() == 1013 && strcmp(manager.set.endpoints[0].name, "Hall"));
    update(&manager, 1013);
    assert(!changes);
    named_report(998, ESP_OK);
    assert(observed.calls == 1 && !strcmp(manager.set.endpoints[0].name, "Hall"));
    assert(changes == (1u << (id % 32)) && value() == 998);
    assert(observed.views == (FABRIC_DEVICE_STATE | FABRIC_DEVICE_ACTIVITY));
    observed = {};
    ESP_ERROR_CHECK(fabric_device_identity_set(&manager, id, "Barometer", "Office"));
    assert(observed.views == FABRIC_DEVICE_METADATA);
    observed = {};
    ESP_ERROR_CHECK(fabric_device_identity_set(&manager, id, "Barometer", "Office"));
    assert(!changes && !observed.views);
    // Unchanged identities must not depend on NVS; a new identity must never publish on a failed save.
    const auto saved_nvs = manager.nvs;
    manager.nvs = 0;
    const auto next_id = manager.next_device_id;
    manager.set.devices[0].node_id = node + 1; // Snapshot now requires a new identity.
    update(&manager, 998, true);
    assert(manager.set.device_count == 1 && manager.set.devices[0].node_id == node + 1 &&
           manager.next_device_id == next_id && !observed.views);
    manager.set.devices[0].node_id = node;
    update(&manager, 998, true);
    assert(observed.views == FABRIC_DEVICE_STATE && manager.next_device_id == next_id);
    manager.nvs = saved_nvs;
    auto sample = [&](uint32_t cluster, uint32_t attr, int16_t v, esp_err_t result = ESP_OK) {
        data_model::report_begin(nullptr, node, false, &manager);
        emit(&manager, cluster, attr, false, v);
        data_model::report_end(nullptr, node, result, &manager);
    };
    assert(manager.activity.ring.count == 1); // Pressure changed to 998 before the second snapshot.
    observed = {};
    sample(0x402, 0, 2152); // Native hundredths differ, public tenths do not.
    sample(0x45, 0, true, ESP_FAIL);
    sample(0x45, 0, false);
    assert(manager.activity.ring.count == 1 && !observed.views);
    sample(0x402, 0, 2161);
    assert(manager.activity.ring.count == 2 && observed.views == (FABRIC_DEVICE_STATE | FABRIC_DEVICE_ACTIVITY));
    auto latest = [&]() -> const device_activity_entry_t & {
        return manager.activity
            .entries[(manager.activity.ring.next + DEVICE_ACTIVITY_CAPACITY - 1) % DEVICE_ACTIVITY_CAPACITY];
    };
    assert(latest().value.number == 21.6 && !strcmp(latest().unit, "celsius"));
    observed = {};
    sample(0x201, 0x16, 3000); // Maximum heating setpoint changes only the available command arguments.
    assert(manager.activity.ring.count == 2 && observed.views == FABRIC_DEVICE_STATE);
    sample(0x201, 0x12, 2200);
    assert(manager.activity.ring.count == 3 && !strcmp(latest().property, "heating_setpoint_c"));
    sample(0x201, 0x1c, 0);
    assert(manager.activity.ring.count == 4 && !strcmp(latest().value.text, "off"));
    // A full-state reader can finish encoding its original view after a topology replacement.
    data_model::device_set snapshot{};
    ESP_ERROR_CHECK(data_model::model::snapshot(manager.set, &snapshot));
    assert(esp_ptr_external_ram(snapshot.devices) && esp_ptr_external_ram(snapshot.endpoints) &&
           esp_ptr_external_ram(snapshot.clusters));
    assert(reinterpret_cast<uintptr_t>(snapshot.clusters) % alignof(data_model::cluster) == 0);
    char *expected_state = nullptr;
    ESP_ERROR_CHECK(fabric_device_list(&manager, FABRIC_DEVICE_STATE, &expected_state));
    // Only local temperature was primed; the old heating setpoint must not cross the subscription gap.
    data_model::report_begin(nullptr, node, true, &manager);
    emit(&manager, 0x001d, 1, true, 0);
    emit(&manager, 0x201, 0, false, 1800);
    emit(&manager, pressure, 0, false, 998);
    data_model::report_end(nullptr, node, ESP_OK, &manager);
    observed = {};
    char *old_state = data_model::json::devices(snapshot, FABRIC_DEVICE_STATE), *new_state = nullptr;
    ESP_ERROR_CHECK(fabric_device_list(&manager, FABRIC_DEVICE_STATE, &new_state));
    assert(old_state && !strcmp(old_state, expected_state) && strcmp(new_state, expected_state));
    fabric_json_free(expected_state);
    fabric_json_free(old_state);
    fabric_json_free(new_state);
    data_model::model::free(&snapshot);
    sample(0x201, 0x12, 2300);
    sample(0x45, 0, false);
    assert(manager.activity.ring.count == 4 && observed.views == FABRIC_DEVICE_STATE);
    const timeval no_clock = {};
    assert(settimeofday(&no_clock, nullptr) == 0);
    for (int32_t i = 0; i < DEVICE_ACTIVITY_CAPACITY + 2; ++i) {
        sample(0x45, 0, i % 2 == 0);
    }
    char *activity_json = nullptr;
    ESP_ERROR_CHECK(fabric_device_activity_list(&manager, &activity_json));
    cJSON *rows = cJSON_Parse(activity_json);
    fabric_json_free(activity_json);
    assert(cJSON_GetArraySize(rows) == DEVICE_ACTIVITY_CAPACITY);
    int32_t direction = 0;
    const cJSON *row;
    cJSON_ArrayForEach(row, rows)
    {
        assert(cJSON_GetObjectItem(row, "device")->valueint == id &&
               cJSON_GetObjectItem(row, "endpoint")->valueint == endpoint);
        assert(!strcmp(cJSON_GetObjectItem(row, "cluster")->valuestring, "boolean_state"));
        assert(!strcmp(cJSON_GetObjectItem(row, "property")->valuestring, "state"));
        assert(cJSON_GetNumberValue(cJSON_GetObjectItem(row, "time")) == 0);
        const auto *current = cJSON_GetObjectItem(row, "current");
        assert((DEVICE_ACTIVITY_CAPACITY + 1 - direction) % 2 == 0 ? cJSON_IsTrue(current) : cJSON_IsFalse(current));
        ++direction;
    }
    cJSON_Delete(rows);
    // Include transaction allocation, decoding, commit and cleanup, not just the final model comparison.
    sample(0x201, 0x1c, 4);
    sample(0x201, 0x15, 500);
    sample(0x201, 0x16, 3000);
    for (uint32_t cluster : {0x402u, 0x201u}) {
        size_t peak = 0;
        int64_t elapsed = 0;
        for (int32_t i = 0; i < 32; i++) {
            ESP_ERROR_CHECK(heap_caps_monitor_local_minimum_free_size_start());
            const size_t start_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
            const int64_t start_us = esp_timer_get_time();
            data_model::report_begin(nullptr, node, false, &manager);
            emit(&manager, cluster, 0, false, 2000 + (i % 2) * 10);
            data_model::report_end(nullptr, node, ESP_OK, &manager);
            elapsed += esp_timer_get_time() - start_us;
            size_t low = heap_caps_get_minimum_free_size(MALLOC_CAP_SPIRAM);
            if (start_free > low && start_free - low > peak) {
                peak = start_free - low;
            }
            ESP_ERROR_CHECK(heap_caps_monitor_local_minimum_free_size_stop());
        }
        ESP_LOGI("contract", "cluster 0x%04" PRIx32 " whole report: avg %" PRId64 " us, peak temporary PSRAM %zu bytes",
                 cluster, (elapsed / 32), peak);
    }
    sample(0x45, 0, false); // Known false baseline for automation.
    ESP_LOGI("contract", "PASS: device activity, baseline, filtering and bounded retention");
    fabric_listener_remove(&manager, signal, &observed);
#if CONFIG_FABRIC_AUTOMATION
#ifndef FABRIC_MCP_HEAP_PROFILE
    // Install before starting any JSON-using worker. The heap profiler uses the shipping allocator.
    allocation_failed = xSemaphoreCreateBinary();
    assert(allocation_failed);
    cJSON_Hooks json_hooks = {.malloc_fn = test_json_alloc, .free_fn = heap_caps_free};
    cJSON_InitHooks(&json_hooks);
#endif
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    auto fired = xSemaphoreCreateBinary();
    assert(fired);
    static const fabric_automation_arg_t fields[] = {{"fail", FABRIC_AUTOMATION_ARG_BOOLEAN}};
    auto enqueue = [](void *ctx, const char *args) -> esp_err_t {
        if (strstr(args, "\"fail\":true")) {
            return ESP_ERR_TIMEOUT;
        }
        xSemaphoreGive(static_cast<SemaphoreHandle_t>(ctx));
        return ESP_OK;
    };
    const fabric_automation_hook_t hooks[] = {{"record", "Record an event", nullptr, 0, enqueue, fired},
                                             {"try_record", "Test queue rejection", fields, 1, enqueue, fired}};
    fabric_automation_handle_t automation;
    const fabric_automation_hook_t duplicate[] = {hooks[0], hooks[0]};
    assert(fabric_automation_init(&manager, duplicate, 2, &automation) == ESP_ERR_INVALID_ARG);
    ESP_ERROR_CHECK(fabric_automation_init(&manager, hooks, 2, &automation));
    char body[768], why[120];
    snprintf(
        body, sizeof(body),
        R"rule({"enabled":true,"when":{"device":%ju,"endpoint":1,"cluster":"boolean_state","property":"state"},"source":"if event.current and not event.previous and matter.get_property(%ju,1,'pressure_measurement','pressure_hpa') < 1000 then automation.invoke_local('record',{}) end"})rule",
        static_cast<uintmax_t>(id), static_cast<uintmax_t>(id));
    ESP_ERROR_CHECK(write_rule(automation, 1, body, why, sizeof(why)));
#ifdef FABRIC_MCP_HEAP_PROFILE
    mcp_heap_profile(&manager, automation, id, [](fabric_handle_t m, int16_t v) { update(m, v); });
#endif
    fabric_automation_deinit(automation);
    ESP_ERROR_CHECK(fabric_automation_init(&manager, hooks, 2, &automation)); // restored rule
    const auto stale = versions[0];
    ESP_ERROR_CHECK(write_rule(automation, 1, body, why, sizeof(why)));
    assert(fabric_automation_rule_remove(automation, stale) == ESP_ERR_INVALID_STATE);

    char *listed = nullptr;
    ESP_ERROR_CHECK(fabric_automation_rule_list(automation, &listed));
    cJSON *saved_rules = cJSON_Parse(listed);
    fabric_json_free(listed);
    const cJSON *saved = cJSON_GetArrayItem(saved_rules, 0);
    assert(cJSON_GetArraySize(saved_rules) == 1 && cJSON_GetObjectItem(saved, "rule_id")->valueint == versions[0].id &&
           cJSON_GetObjectItem(saved, "revision")->valueint == versions[0].revision);
    cJSON_Delete(saved_rules);
    // Load never executes actions. Invalid replacements leave the live rule intact.
    char *code = strstr(body, "if event.current");
    assert(code);
    code[0] = '!';
    assert(write_rule(automation, 1, body, why, sizeof(why)) != ESP_OK);
    assert(xSemaphoreTake(fired, pdMS_TO_TICKS(100)) == pdFALSE); // baseline does not fire
    data_model::report_begin(nullptr, node, false, &manager);
    emit(&manager, 0x45, 0, false, 1);
    data_model::report_end(nullptr, node, ESP_OK, &manager);
    assert(xSemaphoreTake(fired, pdMS_TO_TICKS(2000)) == pdTRUE);
    ESP_ERROR_CHECK(write_rule(automation, 1, nullptr, why, sizeof(why)));
    char typed[880];
    snprintf(
        typed, sizeof(typed),
        R"({"enabled":true,"when":{"device":%ju,"endpoint":1,"cluster":"pressure_measurement","property":"pressure_hpa"},"editor":{"note":"opaque draft"},"source":"if event.previous>1000 or event.current<=1000 then return end; automation.call('record',{}); if event.current>=1050 then automation.skip('pressure_hpa < 1050',event.current) end"})",
        static_cast<uintmax_t>(id));
    ESP_ERROR_CHECK(write_rule(automation, 1, typed, why, sizeof(why)));
    assert(fabric_automation_rule_remove(automation, stale) != ESP_OK);
    assert(versions[0].id != stale.id);
    vTaskDelay(pdMS_TO_TICKS(200));
    const auto check = [&](int16_t pressure_value, bool expected) {
        update(&manager, pressure_value);
        bool actual = xSemaphoreTake(fired, pdMS_TO_TICKS(250)) == pdTRUE;
        if (actual != expected) {
            ESP_LOGE("contract", "pressure %d: expected hook %d got %d", pressure_value, expected, actual);
        }
        assert(actual == expected);
    };
    // Lose the report above 1000 first while sampling, then while copying the sample into the rule.
    // The next successful above-threshold report must still compare against the last good reading below.
    for (int32_t n : {0, 1}) {
        fail_after = n;
        update(&manager, 1003);
        assert(xSemaphoreTake(allocation_failed, pdMS_TO_TICKS(500)) == pdTRUE);
        check(1004, true);
        check(999, false);
    }
    check(1001, true);
    check(1002, false); // A report above threshold is not another edge.
    check(999, false);
    check(1080, false); // Second condition blocks this crossing.
    auto expect_terminal = [&](const char *outcome, const char *why) {
        char *json = nullptr;
        ESP_ERROR_CHECK(fabric_automation_trace_list(automation, &json));
        cJSON *index = cJSON_Parse(json);
        fabric_json_free(json);
        const cJSON *run = cJSON_GetArrayItem(cJSON_GetObjectItem(index, "finished"), 0);
        assert(!strcmp(cJSON_GetStringValue(cJSON_GetObjectItem(run, "outcome")), outcome));
        assert(strstr(cJSON_GetStringValue(cJSON_GetObjectItem(run, "reason")), why));
        assert(cJSON_GetNumberValue(cJSON_GetObjectItem(run, "time")) == 0); // Runs before clock sync.
        cJSON_Delete(index);
    };
    expect_terminal("skipped", "pressure_hpa < 1050: observed 1080");
    check(1040, false); // Making the condition true does not trigger the rule.
    char *invalid = strstr(typed, "if event.previous");
    assert(invalid);
    *invalid = '!';
    assert(write_rule(automation, 1, typed, why, sizeof(why)) != ESP_OK);
    check(990, false);
    check(1040, true); // Bad edit did not replace the rule.
    snprintf(
        body, sizeof(body),
        R"rule({"enabled":true,"when":{"device":%ju,"endpoint":1,"cluster":"pressure_measurement","property":"pressure_hpa"},"source":"for i=1,9 do automation.call('record',{}) end"})rule",
        static_cast<uintmax_t>(id));
    ESP_ERROR_CHECK(write_rule(automation, 1, body, why, sizeof(why)));
    vTaskDelay(pdMS_TO_TICKS(200));
    check(1060, false); // Failing after requesting an action must not submit even the first action.
    char *state = nullptr;
    ESP_ERROR_CHECK(fabric_automation_trace_list(automation, &state));
    assert(strstr(state, "at most eight"));
    fabric_json_free(state);
    snprintf(
        body, sizeof(body),
        R"rule({"enabled":true,"when":{"device":%ju,"endpoint":1,"cluster":"pressure_measurement","property":"pressure_hpa"},"source":"automation.call('record',{}); automation.delay(1); automation.call('record',{})"})rule",
        static_cast<uintmax_t>(id));
    ESP_ERROR_CHECK(write_rule(automation, 1, body, why, sizeof(why)));
    vTaskDelay(pdMS_TO_TICKS(80));
    check(1061, true);
    check(1062, false); // Retrigger during the delay is consumed, not queued.
    assert(xSemaphoreTake(fired, pdMS_TO_TICKS(1200)) == pdTRUE);
    check(1063, true);
    ESP_ERROR_CHECK(write_rule(automation, 1, nullptr, why, sizeof(why)));
    assert(xSemaphoreTake(fired, pdMS_TO_TICKS(1200)) == pdFALSE); // Cancel unsent step
    // A failing first step cancels the next. A sleeping rule in slot 2 cannot stall slot 1.
    snprintf(
        body, sizeof(body),
        R"rule({"enabled":true,"when":{"device":%ju,"endpoint":1,"cluster":"pressure_measurement","property":"pressure_hpa"},"source":"automation.delay(60); automation.call('record',{})"})rule",
        static_cast<uintmax_t>(id));
    ESP_ERROR_CHECK(write_rule(automation, 2, body, why, sizeof(why)));
    vTaskDelay(pdMS_TO_TICKS(50));
    check(1064, false);
    snprintf(
        body, sizeof(body),
        R"rule({"enabled":true,"when":{"device":%ju,"endpoint":1,"cluster":"pressure_measurement","property":"pressure_hpa"},"source":"automation.call('try_record',{fail=event.current==1065});automation.call('record',{})"})rule",
        static_cast<uintmax_t>(id));
    ESP_ERROR_CHECK(write_rule(automation, 1, body, why, sizeof(why)));
    vTaskDelay(pdMS_TO_TICKS(50));
    check(1065, false);
    expect_terminal("failed", "Step 1: try_record: ESP_ERR_TIMEOUT");
    ESP_ERROR_CHECK(fabric_automation_trace_list(automation, &state));
    assert(strstr(state, "ESP_ERR_TIMEOUT"));
    fabric_json_free(state);
    check(1066, true);
    xSemaphoreTake(fired, pdMS_TO_TICKS(100));
    ESP_ERROR_CHECK(write_rule(automation, 2, nullptr, why, sizeof(why)));
    // Unconfigured weather and an unsynchronized clock must not suppress an independent property trigger.
    snprintf(
        body, sizeof(body),
        R"rule({"enabled":true,"independent":true,"when":[{"name":"p","device":%ju,"endpoint":1,"cluster":"pressure_measurement","property":"pressure_hpa"},{"name":"t","weather":"temperature_c"},{"name":"clock","clock":"minute"}],"source":"if event.previous.p and event.current.p > event.previous.p and event.current.t==nil and event.current.clock==nil then automation.call('record',{}) end"})rule",
        static_cast<uintmax_t>(id));
    ESP_ERROR_CHECK(write_rule(automation, 1, body, why, sizeof(why)));
    assert(xSemaphoreTake(fired, pdMS_TO_TICKS(150)) == pdFALSE);
    check(1068, true);
    // Set only the emulator clock. A plausible wall time is not proof of synchronization.
    assert(setenv("TZ", "TST-2", 1) == 0);
    tzset();
    const timeval friday = {.tv_sec = 1795196700, .tv_usec = 0}; // Friday 17:45 UTC, 19:45 board time.
    assert(settimeofday(&friday, nullptr) == 0);
    snprintf(
        body, sizeof(body),
        R"rule({"enabled":true,"when":{"device":%ju,"endpoint":1,"cluster":"pressure_measurement","property":"pressure_hpa"},"source":"local t=automation.local_time(); if t==nil then return 'unsynced' end; if t.weekday==5 and t.hour==19 and t.minute==45 then automation.call('record',{}) end"})rule",
        static_cast<uintmax_t>(id));
    ESP_ERROR_CHECK(write_rule(automation, 1, body, why, sizeof(why)));
    vTaskDelay(pdMS_TO_TICKS(200));
    check(1070, false);
    ESP_ERROR_CHECK(fabric_automation_trace_list(automation, &state));
    assert(strstr(state, "\"reason\":\"unsynced\""));
    fabric_json_free(state);
    ESP_ERROR_CHECK(esp_event_post(NETIF_SNTP_EVENT, NETIF_SNTP_TIME_SYNC, nullptr, 0, portMAX_DELAY));
    assert(xSemaphoreTake(fired, pdMS_TO_TICKS(250)) == pdFALSE);
    check(1080, true);
    ESP_ERROR_CHECK(fabric_device_activity_list(&manager, &activity_json));
    rows = cJSON_Parse(activity_json);
    fabric_json_free(activity_json);
    const double observed_at = cJSON_GetNumberValue(cJSON_GetObjectItem(cJSON_GetArrayItem(rows, 0), "time"));
    assert(observed_at >= friday.tv_sec && observed_at < friday.tv_sec + 60);
    cJSON_Delete(rows);
    // Friday 19:59:59 local. Only the next shared minute boundary opens the window.
    auto near_boundary = [](time_t sec) {
        timeval t = {.tv_sec = sec, .tv_usec = 120000};
        assert(settimeofday(&t, nullptr) == 0);
    };
    near_boundary(friday.tv_sec + 899);
    snprintf(
        body, sizeof(body),
        R"rule({"enabled":true,"when":[{"name":"pressure","device":%ju,"endpoint":1,"cluster":"pressure_measurement","property":"pressure_hpa"},{"name":"clock","clock":"minute"}],"source":"local function ready(s) return s.pressure>1000 and s.clock.weekday==5 and s.clock.hour>=20 and s.clock.hour<22 end; if ready(event.current) and not ready(event.previous) then automation.call('record',{}) end"})rule",
        static_cast<uintmax_t>(id));
    ESP_ERROR_CHECK(write_rule(automation, 1, body, why, sizeof(why)));
    assert(xSemaphoreTake(fired, pdMS_TO_TICKS(150)) == pdFALSE);
    assert(xSemaphoreTake(fired, pdMS_TO_TICKS(2000)) == pdTRUE); // no property report
    // Advance within the same minute: resync must re-arm the wait but not fire an action.
    near_boundary(friday.tv_sec + 959);
    ESP_ERROR_CHECK(esp_event_post(NETIF_SNTP_EVENT, NETIF_SNTP_TIME_SYNC, nullptr, 0, portMAX_DELAY));
    assert(xSemaphoreTake(fired, pdMS_TO_TICKS(1300)) == pdFALSE); // 20:01, still inside
    check(999, false);
    check(1013, true); // the property can also make the joint test become true
    // Friday is the second selected day. "At" fires on minute arrival, not subsequent sensor edges in that minute.
    near_boundary(friday.tv_sec + 1019); // 20:01:59
    snprintf(
        body, sizeof(body),
        R"rule({"enabled":true,"when":[{"name":"p","device":%ju,"endpoint":1,"cluster":"pressure_measurement","property":"pressure_hpa"},{"name":"clock","clock":"minute"}],"source":"local now=event.current.clock; if now.weekday==5 and now.hour*60+now.minute==1202 and event.previous.clock.minute~=now.minute and event.current.p>1000 then automation.call('record',{}) end"})rule",
        static_cast<uintmax_t>(id));
    ESP_ERROR_CHECK(write_rule(automation, 1, body, why, sizeof(why)));
    assert(xSemaphoreTake(fired, pdMS_TO_TICKS(180)) == pdFALSE);
    assert(xSemaphoreTake(fired, pdMS_TO_TICKS(1800)) == pdTRUE);
    check(999, false);
    check(1009, false);
    // The same time window used under If is read only on a property trigger.
    snprintf(
        body, sizeof(body),
        R"rule({"enabled":true,"when":{"device":%ju,"endpoint":1,"cluster":"pressure_measurement","property":"pressure_hpa"},"source":"local v=automation.local_time(); if v.weekday~=5 or v.hour~=20 or v.minute~=2 then return automation.skip('outside Friday window') end; automation.call('record',{})"})rule",
        static_cast<uintmax_t>(id));
    ESP_ERROR_CHECK(write_rule(automation, 1, body, why, sizeof(why)));
    vTaskDelay(pdMS_TO_TICKS(80));
    check(1013, true);
    // Two properties in one committed report must not expose an intermediate combination.
    snprintf(
        body, sizeof(body),
        R"rule({"enabled":true,"when":[{"name":"pressure","device":%ju,"endpoint":1,"cluster":"pressure_measurement","property":"pressure_hpa"},{"name":"open","device":%ju,"endpoint":1,"cluster":"boolean_state","property":"state"}],"source":"local p,c=event.previous,event.current; if p.open and p.pressure==1013 and not c.open and c.pressure==901 then automation.call('record',{}) end"})rule",
        static_cast<uintmax_t>(id), static_cast<uintmax_t>(id));
    ESP_ERROR_CHECK(write_rule(automation, 1, body, why, sizeof(why)));
    vTaskDelay(pdMS_TO_TICKS(100));
    data_model::report_begin(nullptr, node, false, &manager);
    emit(&manager, 0x403, 0, false, 901);
    emit(&manager, 0x45, 0, false, 0);
    data_model::report_end(nullptr, node, ESP_OK, &manager);
    assert(xSemaphoreTake(fired, pdMS_TO_TICKS(500)) == pdTRUE);
    ESP_ERROR_CHECK(write_rule(automation, 1, nullptr, why, sizeof(why)));
    // Keep one run sleeping while the other slot completes more than the entire history.
    snprintf(
        body, sizeof(body),
        R"rule({"enabled":true,"when":{"device":%ju,"endpoint":1,"cluster":"pressure_measurement","property":"pressure_hpa"},"source":"automation.delay(60)"})rule",
        static_cast<uintmax_t>(id));
    ESP_ERROR_CHECK(write_rule(automation, 2, body, why, sizeof(why)));
    vTaskDelay(pdMS_TO_TICKS(60));
    static SemaphoreHandle_t notifications;
    notifications = xSemaphoreCreateCounting(255, 0);
    assert(notifications);
    fabric_automation_listener_set(
        automation,
        [](void *, fabric_automation_view_t view) {
            if (view == FABRIC_AUTOMATION_TRACES) {
                xSemaphoreGive(notifications);
            }
        },
        nullptr);
    check(902, false);
    assert(!uxSemaphoreGetCount(notifications)); // The delay started, but no run has finished.
    char *json = nullptr;
    ESP_ERROR_CHECK(fabric_automation_trace_list(automation, &json));
    cJSON *index = cJSON_Parse(json);
    fabric_json_free(json);
    const cJSON *last_trace = cJSON_GetArrayItem(cJSON_GetObjectItem(index, "finished"), 0);
    assert(strstr(cJSON_GetObjectItem(last_trace, "trigger")->valuestring, "2 inputs changed"));
    uint32_t sleeping = cJSON_GetObjectItem(last_trace, "id")->valueint + 1;
    cJSON_Delete(index);
    snprintf(
        body, sizeof(body),
        R"rule({"enabled":true,"when":{"device":%ju,"endpoint":1,"cluster":"pressure_measurement","property":"pressure_hpa"},"source":"automation.call('record',{})"})rule",
        static_cast<uintmax_t>(id));
    ESP_ERROR_CHECK(write_rule(automation, 1, body, why, sizeof(why)));
    vTaskDelay(pdMS_TO_TICKS(60));
    constexpr int32_t capacity = CONFIG_FABRIC_AUTOMATION_TRACE_CAPACITY;
    for (int32_t i = 0; i < capacity + 2; i++) {
        check(930 + i, true);
        // The hook signals acceptance before the evaluation worker publishes its finished trace.
        assert(xSemaphoreTake(notifications, pdMS_TO_TICKS(500)) == pdTRUE);
    }
    ESP_ERROR_CHECK(fabric_automation_trace_list(automation, &json));
    index = cJSON_Parse(json);
    fabric_json_free(json);
    auto finished = cJSON_GetObjectItem(index, "finished");
    assert(cJSON_GetObjectItem(index, "capacity")->valueint == capacity);
    assert(!uxSemaphoreGetCount(notifications));
    assert(cJSON_GetArraySize(finished) == capacity);

    assert(cJSON_GetObjectItem(cJSON_GetArrayItem(finished, 0), "id")->valueint == sleeping + capacity + 2);
    assert(cJSON_GetObjectItem(cJSON_GetArrayItem(finished, capacity - 1), "id")->valueint == sleeping + 3);
    cJSON_Delete(index);
    assert(fabric_automation_trace_read(automation, sleeping + 1, &json) == ESP_ERR_NOT_FOUND);
    assert(fabric_automation_trace_read(automation, sleeping, &json) == ESP_ERR_NOT_FOUND);
    near_boundary(friday.tv_sec + 86400); // A wall-clock jump must not stretch an active run.
    ESP_ERROR_CHECK(write_rule(automation, 2, nullptr, why, sizeof(why)));
    ESP_ERROR_CHECK(fabric_automation_trace_read(automation, sleeping, &json));
    assert(strstr(json, "cancelled"));
    cJSON *cancelled = cJSON_Parse(json);
    const double started_at = cJSON_GetNumberValue(cJSON_GetObjectItem(cancelled, "time"));
    assert(started_at >= friday.tv_sec + 1019 && started_at < friday.tv_sec + 1100);
    const double duration = cJSON_GetNumberValue(cJSON_GetObjectItem(cancelled, "elapsed_ms"));
    assert(duration > 0 && duration < 60000);
    cJSON_Delete(cancelled);
    fabric_json_free(json);
    ESP_ERROR_CHECK(fabric_automation_trace_list(automation, &json));
    index = cJSON_Parse(json);
    fabric_json_free(json);
    assert(xSemaphoreTake(notifications, 0) == pdTRUE && !uxSemaphoreGetCount(notifications));
    finished = cJSON_GetObjectItem(index, "finished");
    assert(cJSON_GetArraySize(finished) == capacity);
    assert(cJSON_GetObjectItem(cJSON_GetArrayItem(finished, 0), "id")->valueint == sleeping);
    cJSON_Delete(index);
    fabric_automation_deinit(automation);
    ESP_ERROR_CHECK(fabric_automation_init(&manager, hooks, 2, &automation));
    ESP_ERROR_CHECK(fabric_automation_trace_list(automation, &json));
    index = cJSON_Parse(json);
    fabric_json_free(json);
    assert(!cJSON_GetArraySize(cJSON_GetObjectItem(index, "finished")));
    cJSON_Delete(index);
    test_inflight_edit(&manager, automation, id, fired);
    fabric_automation_deinit(automation);
    // In this isolated emulator partition, restore must distinguish an oversized record from allocator failure.
    nvs_handle_t rules;
    ESP_ERROR_CHECK(nvs_open_from_partition("rules", "automation", NVS_READWRITE, &rules));
    char *oversized = static_cast<char *>(malloc(3074));
    assert(oversized);
    memset(oversized, 'x', 3073);
    oversized[3073] = 0;
    ESP_ERROR_CHECK(nvs_set_str(rules, "r32", oversized));
    free(oversized);
    ESP_ERROR_CHECK(nvs_commit(rules));
    assert(fabric_automation_init(&manager, hooks, 2, &automation) == ESP_ERR_INVALID_SIZE);
    ESP_ERROR_CHECK(nvs_erase_key(rules, "r32"));
    ESP_ERROR_CHECK(nvs_commit(rules));
    nvs_close(rules);
    demo_init_json_memory();
    vSemaphoreDelete(allocation_failed);
    vSemaphoreDelete(notifications);
    vSemaphoreDelete(fired);
    ESP_LOGI("contract", "PASS: contact edge runs action without HTTP");
#endif
    ESP_ERROR_CHECK(fabric_listener_add(&manager, signal, &observed));
    // Two logical siblings on one node. The listener sees one committed mask, not each raw attribute.
    data_model::report_begin(nullptr, node, true, &manager);
    for (uint16_t ep = 1; ep <= 2; ++ep) {
        emit(&manager, 0x001d, 1, true, 0, ep);
        emit(&manager, 0x45, 0, false, 0, ep);
    }
    observed = {};
    data_model::report_end(nullptr, node, ESP_OK, &manager);
    assert(manager.set.device_count == 2 && observed.devices == UINT32_MAX);
    uint32_t hints[2] = {};
    for (size_t i = 0; i < manager.set.device_count; ++i) {
        const auto &device = manager.set.devices[i];
        assert(device.root_endpoint_id == 1 || device.root_endpoint_id == 2);
        hints[device.root_endpoint_id - 1] = 1u << (device.id % 32);
    }
    assert(hints[0] && hints[1] && hints[0] != hints[1]);
    observed = {};
    data_model::report_begin(nullptr, node, false, &manager);
    emit(&manager, 0x45, 0, false, 1, 1);
    emit(&manager, 0x45, 0, false, 0, 2); // Reported, but unchanged.
    assert(observed.calls == 0);
    data_model::report_end(nullptr, node, ESP_OK, &manager);
    assert(observed.calls == 1 && observed.devices == hints[0]);
    observed = {};
    data_model::report_begin(nullptr, node, false, &manager);
    emit(&manager, 0x45, 0, false, 0, 1);
    emit(&manager, 0x45, 0, false, 1, 2);
    data_model::report_end(nullptr, node, ESP_OK, &manager);
    assert(observed.calls == 1 && observed.devices == (hints[0] | hints[1]));
    fabric_listener_remove(&manager, signal, &observed);
    test_directory_reconciliation(&manager);
#ifndef FABRIC_MCP_HEAP_PROFILE
    ESP_ERROR_CHECK(esp_netif_init());
#if !CONFIG_FABRIC_AUTOMATION
    ESP_ERROR_CHECK(esp_event_loop_create_default());
#endif
    const fabric_config_t config = {.max_nodes = 8, .subscription_interval_s_min = 0, .subscription_interval_s_max = 30};
    for (uint32_t i = 0; i < 2; ++i) {
        fabric_handle_t handle = nullptr;
        ESP_ERROR_CHECK(fabric_init(&config, &handle));
        char *nodes = nullptr;
        ESP_ERROR_CHECK(fabric_matter_node_list(handle, &nodes));
        fabric_json_free(nodes);
        ESP_ERROR_CHECK(fabric_deinit(handle));
    }
    ESP_LOGI("contract", "PASS: fabric deinit releases the controller for reinit");
#endif
    ESP_LOGI("contract", "PASS: pressure, atomic discard, scalar reads and automation");
}
