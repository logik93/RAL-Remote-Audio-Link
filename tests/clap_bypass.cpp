#include <clap/clap.h>
#include <dlfcn.h>
#include <cstdio>
#include <initializer_list>

namespace {
const void* hostExtension(const clap_host_t*, const char*) { return nullptr; }
void hostRequest(const clap_host_t*) {}
bool discardOutput(const clap_output_events_t*, const clap_event_header_t*) { return true; }

uint32_t eventCount(const clap_input_events_t*) { return 1; }
const clap_event_header_t* getEvent(const clap_input_events_t* list, uint32_t index) {
    return index == 0 ? static_cast<clap_event_header_t*>(list->ctx) : nullptr;
}

bool test(const clap_plugin_t* plugin) {
    const auto* params = static_cast<const clap_plugin_params_t*>(
        plugin->get_extension(plugin, CLAP_EXT_PARAMS));
    if (!params || params->count(plugin) != 1) return false;
    clap_param_info_t info{};
    if (!params->get_info(plugin, 0, &info) || !(info.flags & CLAP_PARAM_IS_BYPASS)) return false;
    const clap_output_events_t output{nullptr, discardOutput};
    for (void* cookie : {info.cookie, static_cast<void*>(nullptr)}) {
        for (double value : {1.0, 0.0}) {
            clap_event_param_value_t event{};
            event.header.size = sizeof(event);
            event.header.space_id = CLAP_CORE_EVENT_SPACE_ID;
            event.header.type = CLAP_EVENT_PARAM_VALUE;
            event.param_id = info.id;
            event.cookie = cookie;
            event.note_id = event.port_index = event.channel = event.key = -1;
            event.value = value;
            const clap_input_events_t input{&event.header, eventCount, getEvent};
            params->flush(plugin, &input, &output);
            double result = -1;
            if (!params->get_value(plugin, info.id, &result) || result != value) return false;
        }
    }
    return true;
}
}

int main(int argc, char** argv) {
    if (argc != 2) return 1;
    auto* library = dlopen(argv[1], RTLD_NOW | RTLD_LOCAL);
    if (!library) { std::fprintf(stderr, "%s\n", dlerror()); return 2; }
    const auto* entry = static_cast<const clap_plugin_entry_t*>(dlsym(library, "clap_entry"));
    if (!entry || !entry->init(argv[1])) return 3;
    const auto* factory = static_cast<const clap_plugin_factory_t*>(entry->get_factory(CLAP_PLUGIN_FACTORY_ID));
    const clap_host_t host{CLAP_VERSION, nullptr, "RAL Test", "RAL", "", "1",
                           hostExtension, hostRequest, hostRequest, hostRequest};
    const auto* plugin = factory ? factory->create_plugin(factory, &host, "org.ralproject.ral") : nullptr;
    const bool success = plugin && plugin->init(plugin) && test(plugin);
    if (plugin) plugin->destroy(plugin);
    entry->deinit();
    dlclose(library);
    if (success) std::puts("CLAP bypass changed 0 → 1 → 0 with and without parameter cookie");
    return success ? 0 : 4;
}
