#include <algorithm>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "common.h"
#include "dcp_builder.h"
#include "dcp_patcher.h"
#include "gdi_reader.h"
#include "ipbin_editor.h"

#ifndef DCTOOL_VERSION
#define DCTOOL_VERSION "1.0.0"
#endif

namespace {


int fail(const std::string& message) {
  std::cerr << "dctool: " << message << "\n";
  return 1;
}

bool has_flag(const std::vector<std::string>& args, const std::string& flag) {
  return std::find(args.begin(), args.end(), flag) != args.end();
}

std::string option_value(const std::vector<std::string>& args,
                         const std::string& name) {
  for (size_t i = 0; i + 1 < args.size(); ++i) {
    if (args[i] == name) return args[i + 1];
  }
  const std::string prefix = name + "=";
  for (const auto& arg : args) {
    if (arg.rfind(prefix, 0) == 0) return arg.substr(prefix.size());
  }
  return {};
}

void print_help() {
  std::cout
      << "dctool " << DCTOOL_VERSION << " - Dreamcast disc toolkit\n\n"
      << "Usage:\n"
      << "  dctool ipbin read <IP.BIN> [--json]\n"
      << "  dctool ipbin write <in> <out> [options]\n"
      << "  dctool gdi info <game.gdi> [--output <json>]\n"
      << "  dctool gdi extract-ipbin <game.gdi> <out>\n"
      << "  dctool dcp build <original-dir> <modified-dir> <out.dcp> [options]\n"
      << "  dctool dcp apply <patch.dcp> <disc-dir> <out-dir> [options]\n\n"
      << "IP.BIN write options:\n"
      << "  --product-name <text>      --product-number <text>\n"
      << "  --product-version <text>   --release-date <text>\n"
      << "  --boot-filename <text>     --maker-id <text>\n"
      << "  --hardware-id <text>       --software-type <text>\n"
      << "  --peripherals <hex>        --region <keep|J|U|E|JUE>\n"
      << "  --region-free              --vga=<on|off|keep>\n"
      << "  --json\n\n"
      << "DCP options:\n"
      << "  --no-xdelta                Store changed files whole instead of xdelta\n"
      << "  --xdelta3 <path>           Use a specific xdelta3 executable\n"
      << "  --ignore-checksum          Pass -n to xdelta3 while applying\n"
      << "  --progress                 Print progress lines to stderr\n"
      << "  --json                     Print one JSON result object\n\n"
      << "DCP files are ZIP containers compatible with Universal Dreamcast\n"
      << "Patcher (UDP) v2.1.7: bootsector/IP.BIN, full-file entries, and\n"
      << "xdelta/<path>.xdelta deltas.\n";
}

int command_ipbin(const std::vector<std::string>& args) {
  if (args.size() < 2) return fail("ipbin needs read or write");
  const std::string& action = args[1];
  if (action == "read") {
    if (args.size() < 3) return fail("ipbin read needs an IP.BIN path");
    const auto info = dctool::read_ipbin(args[2]);
    std::cout << dctool::ipbin_json(info, args[2]) << "\n";
    return 0;
  }
  if (action != "write") return fail("unknown ipbin action: " + action);
  if (args.size() < 4) return fail("ipbin write needs <in> <out>");

  auto info = dctool::read_ipbin(args[2]);
  const std::string output = args[3];
  auto set = [&](const std::string& name, std::string& field) {
    const std::string value = option_value(args, name);
    if (!value.empty()) field = value;
  };
  set("--product-name", info.product_name);
  set("--product-number", info.product_number);
  set("--product-version", info.product_version);
  set("--release-date", info.release_date);
  set("--boot-filename", info.boot_filename);
  set("--maker-id", info.maker_id);
  set("--hardware-id", info.hardware_id);
  set("--software-type", info.software_type);
  set("--peripherals", info.peripherals);

  if (has_flag(args, "--region-free")) {
    dctool::set_region_free(info);
  } else {
    const std::string region = option_value(args, "--region");
    if (!region.empty()) dctool::set_regions(info, region);
  }

  std::string vga = option_value(args, "--vga");
  if (vga.empty()) {
    for (const auto& arg : args) {
      if (arg == "--vga") vga = "on";
    }
  }
  if (vga == "on" || vga == "true" || vga == "1") {
    dctool::set_vga(info, true);
  } else if (vga == "off" || vga == "false" || vga == "0") {
    dctool::set_vga(info, false);
  } else if (!vga.empty() && vga != "keep") {
    return fail("--vga must be on, off, or keep");
  }

  dctool::write_ipbin(info, output);
  if (has_flag(args, "--json")) {
    std::cout << dctool::ipbin_json(info, output) << "\n";
  } else {
    std::cout << "Wrote IP.BIN: " << output << "\n";
  }
  return 0;
}

int command_gdi(const std::vector<std::string>& args) {
  if (args.size() < 2) return fail("gdi needs info or extract-ipbin");
  const std::string& action = args[1];
  if (action == "info") {
    if (args.size() < 3) return fail("gdi info needs a .gdi path");
    const std::string json = dctool::gdi_json(args[2]);
    const std::string output = option_value(args, "--output");
    if (!output.empty()) {
      std::ofstream out(dctool::from_utf8(output), std::ios::binary | std::ios::trunc);
      if (!out) return fail("cannot write " + output);
      out << json << "\n";
    }
    if (output.empty() || !has_flag(args, "--quiet")) {
      std::cout << json << "\n";
    }
    return 0;
  }
  if (action == "extract-ipbin") {
    if (args.size() < 4) return fail("gdi extract-ipbin needs <game.gdi> <out>");
    const auto data = dctool::extract_ipbin_from_gdi(args[2]);
    if (!dctool::write_file(dctool::from_utf8(args[3]), data)) {
      return fail("cannot write " + args[3]);
    }
    std::cout << "Extracted IP.BIN: " << args[3] << "\n";
    return 0;
  }
  return fail("unknown gdi action: " + action);
}

int command_dcp(const std::vector<std::string>& args) {
  if (args.size() < 2) return fail("dcp needs build or apply");
  const std::string& action = args[1];
  const bool json = has_flag(args, "--json");
  const bool progress = has_flag(args, "--progress");
  const std::string xdelta = option_value(args, "--xdelta3");
  auto on_progress = [&](int percent, const std::string& phase) {
    if (progress) std::cerr << "PROGRESS " << percent << "% " << phase << "\n";
  };

  if (action == "build") {
    if (args.size() < 5) {
      return fail("dcp build needs <original-dir> <modified-dir> <out.dcp>");
    }
    dctool::DcpBuildOptions options;
    options.use_xdelta = !has_flag(args, "--no-xdelta");
    options.xdelta_path = xdelta;
    options.progress = on_progress;
    const auto result =
        dctool::dcp_build(args[2], args[3], args[4], options);
    if (!result.success) return fail(result.error);
    if (json) {
      std::cout << "{"
                << "\"success\":true,"
                << "\"output\":" << dctool::json_string(result.output_path) << ","
                << "\"files_added\":" << result.files_added << ","
                << "\"files_diffed\":" << result.files_diffed << ","
                << "\"files_unchanged\":" << result.files_unchanged << ","
                << "\"ipbin_replaced\":"
                << dctool::json_bool(result.ipbin_replaced) << ","
                << "\"xdelta_used\":" << dctool::json_bool(result.xdelta_used) << ","
                << "\"output_size\":" << result.output_size << "}\n";
    } else {
      std::cout << "DCP built: " << result.output_path << "\n"
                << "  added: " << result.files_added
                << ", diffed: " << result.files_diffed
                << ", unchanged: " << result.files_unchanged << "\n"
                << "  xdelta: " << (result.xdelta_used ? "yes" : "no")
                << ", IP.BIN: " << (result.ipbin_replaced ? "replaced" : "unchanged")
                << ", size: " << result.output_size << " bytes\n";
    }
    return 0;
  }

  if (action == "apply") {
    if (args.size() < 5) {
      return fail("dcp apply needs <patch.dcp> <disc-dir> <out-dir>");
    }
    dctool::DcpApplyOptions options;
    options.ignore_checksum = has_flag(args, "--ignore-checksum");
    options.xdelta_path = xdelta;
    options.progress = on_progress;
    const auto result =
        dctool::dcp_apply(args[2], args[3], args[4], options);
    if (!result.success) return fail(result.error);
    if (json) {
      std::cout << "{"
                << "\"success\":true,"
                << "\"output_dir\":" << dctool::json_string(args[4]) << ","
                << "\"files_patched\":" << result.files_patched << ","
                << "\"xdelta_applied\":" << result.xdelta_applied << ","
                << "\"ipbin_replaced\":"
                << dctool::json_bool(result.ipbin_replaced) << "}\n";
    } else {
      std::cout << "DCP applied to: " << args[4] << "\n"
                << "  files patched: " << result.files_patched
                << ", xdelta deltas: " << result.xdelta_applied
                << ", IP.BIN: " << (result.ipbin_replaced ? "replaced" : "unchanged")
                << "\n";
    }
    return 0;
  }

  return fail("unknown dcp action: " + action);
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> args;
  for (int i = 1; i < argc; ++i) args.push_back(argv[i]);

  if (args.empty() || args[0] == "--help" || args[0] == "-h" || args[0] == "help") {
    print_help();
    return 0;
  }
  if (args[0] == "--version" || args[0] == "-V" || args[0] == "version") {
    std::cout << "dctool " << DCTOOL_VERSION << "\n";
    return 0;
  }

  try {
    if (args[0] == "ipbin") return command_ipbin(args);
    if (args[0] == "gdi") return command_gdi(args);
    if (args[0] == "dcp") return command_dcp(args);
    return fail("unknown command: " + args[0]);
  } catch (const std::exception& error) {
    return fail(error.what());
  }
}
