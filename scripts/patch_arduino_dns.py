"""Build the Arduino 3.3.11, 3.3.12 and 4.0.0 NetworkManager with the DNS cache clear in TCP/IP context."""

import json
from pathlib import Path


BEFORE = """    hasGlobalV6 = hasGlobalV6Now;
    hasGlobalV4 = hasGlobalV4Now;
    dns_clear_cache();"""

AFTER = """    // Clearing pending DNS requests can invoke the SNTP retry callback here.
    const esp_err_t status = esp_netif_tcpip_exec([](void *) -> esp_err_t {
      dns_clear_cache();
      return ESP_OK;
    }, nullptr);
    if (status != ESP_OK) {
      log_e("Failed to clear DNS cache: %s", esp_err_to_name(status));
      return 0;
    }
    hasGlobalV6 = hasGlobalV6Now;
    hasGlobalV4 = hasGlobalV4Now;"""


def patch_network_manager(env, node):
    framework = Path(env.PioPlatform().get_package_dir("framework-arduinoespressif32"))
    upstream = framework / "libraries/Network/src/NetworkManager.cpp"
    if Path(node.srcnode().get_abspath()).resolve() != upstream.resolve():
        return node
    source = upstream.read_text(encoding="utf-8")
    version = json.loads((framework / "package.json").read_text())["version"]
    if version not in ("3.3.11", "3.3.12", "4.0.0") or source.count(BEFORE) != 1:
        raise RuntimeError("Review the Arduino DNS cache patch for this framework version")

    patched = source.replace(BEFORE, AFTER)

    def write_patch(target, source, env):
        Path(target[0].get_abspath()).write_text(patched, encoding="utf-8")

    # Track generation so a cleanup after configuration cannot orphan the object.
    generated = env.Command(
        "$BUILD_DIR/patched/NetworkManager.cpp",
        [str(upstream), "$PROJECT_DIR/scripts/patch_arduino_dns.py"],
        write_patch,
    )
    # Compile with the Network library's environment so its local headers resolve.
    # One node, not the list: on a first build with a custom sdkconfig the platform runs its own middleware after this.
    return env.Object(generated)[0]


Import("env")
env.AddBuildMiddleware(patch_network_manager, "*NetworkManager.cpp")
