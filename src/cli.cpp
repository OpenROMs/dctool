#include <algorithm>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include "common.h"
#include "dcp_builder.h"
#include "dcp_patcher.h"
#include "gdi_detect.h"
#include "gdi_extract.h"
#include "gdi_fix.h"
#include "gdi_reader.h"
#include "gdi_shrink.h"
#include "gdi_sorttxt.h"
#include "gdi_to_iso.h"
#include "ipbin_editor.h"

#ifndef DCTOOL_VERSION
#define DCTOOL_VERSION "2.1.1"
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

bool option_present(const std::vector<std::string>& args,
                    const std::string& name) {
  const std::string prefix = name + "=";
  for (const auto& arg : args) {
    if (arg == name || arg.rfind(prefix, 0) == 0) return true;
  }
  return false;
}

std::string positional_arg(const std::vector<std::string>& args, size_t index) {
  if (index >= args.size()) return {};
  if (!args[index].empty() && args[index][0] == '-') return {};
  return args[index];
}

void print_help() {
  std::cout
      << "dctool " << DCTOOL_VERSION << " - Dreamcast disc toolkit\n\n"
      << "Usage:\n"
      << "  dctool ipbin read <IP.BIN|disc.gdi|disc.cue|disc.cdi> [--json]\n"
      << "  dctool ipbin write <in> <out> [options]\n"
      << "  dctool ipbin write <disc.gdi|disc.cue|disc.cdi> --in-place [options]\n"
      << "  dctool gdi info <game.gdi> [--output <json>]\n"
      << "  dctool gdi extract-ipbin <game.gdi> <out>\n"
      << "  dctool gdi extract <game.gdi> <out-dir> [--sorttxt] [--bootsector] [--json]\n"
      << "  dctool gdi sorttxt <game.gdi> [out.txt] [options]\n"
      << "  dctool gdi shrink <game.gdi> [out-dir] [--keep-backup|--no-backup] [--json]\n"
      << "  dctool gdi fix <game.gdi> <out.gdi>\n"
      << "  dctool gdi to-iso <game.gdi> <out.iso>\n"
      << "  dctool dcp build <original-dir> <modified-dir> <out.dcp> [options]\n"
      << "  dctool dcp apply <patch.dcp> <disc-dir> <out-dir> [options]\n\n"
      << "GDI sorttxt options:\n"
      << "  --crit=<ex_loc|size|name>  Sort criterion (case toggles direction)\n"
      << "  --prefix=<path>            Path prefix in each entry (default: data)\n"
      << "  --dummy=<name>             Dummy filename appended last (default: 0.0)\n"
      << "  --spacer=<n>               Importance step between entries (default: 1)\n"
      << "  --biggest-outer            Put biggest files at the disc's outer edge\n"
      << "  --smallest-outer           Put smallest files at the disc's outer edge\n\n"
      << "IP.BIN write options:\n"
      << "  --product-name <text>      --product-number <text>\n"
      << "  --product-version <text>   --release-date <text>\n"
      << "  --boot-filename <text>     --maker-id <text>\n"
      << "  --hardware-id <text>       --software-type <text>\n"
      << "  --peripherals <hex>        --region <keep|J|U|E|JUE>\n"
      << "  --region-free              --vga=<on|off|keep>\n"
      << "  --in-place                 Edit the disc image in place\n"
      << "  --json\n\n"
      << "IP.BIN read/write accepts a raw IP.BIN, GDI, CUE/BIN or CDI image.\n\n"
      << "DCP options:\n"
      << "  --no-xdelta                Store changed files whole instead of xdelta\n"
      << "  --xdelta3 <path>           Use a specific xdelta3 executable\n"
      << "  --ignore-checksum          Pass -n to xdelta3 while applying\n"
      << "  --progress                 Print progress lines to stderr\n"
      << "  --json                     Print one JSON result object\n\n"
      << "DCP files are ZIP containers compatible with Universal Dreamcast\n"
      << "Patcher (UDP) v2.1.9: bootsector/IP.BIN, full-file entries, and\n"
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
  if (args.size() < 3) return fail("ipbin write needs <in> <out>");
  const bool in_place = has_flag(args, "--in-place") || has_flag(args, "-i");
  const std::string output =
      in_place ? args[2] : positional_arg(args, 3);
  if (output.empty()) {
    return fail("ipbin write needs <in> <out> (or --in-place)");
  }

  auto info = dctool::read_ipbin(args[2]);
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

  if (in_place) {
    dctool::write_ipbin_in_place(info);
  } else {
    dctool::write_ipbin(info, output);
  }
  if (has_flag(args, "--json")) {
    std::cout << dctool::ipbin_json(info, output) << "\n";
  } else {
    std::cout << (in_place ? "Updated IP.BIN in place: " : "Wrote IP.BIN: ")
              << output << "\n";
  }
  return 0;
}

void print_gdi_help() {
  std::cout
      << "dctool gdi - Dreamcast GDI tools\n\n"
      << "Usage:\n"
      << "  dctool gdi info <game.gdi> [--output <json>] [--quiet]\n"
      << "  dctool gdi extract-ipbin <game.gdi> <out>\n"
      << "  dctool gdi extract <game.gdi> <out-dir> [--sorttxt] [--bootsector] [--json]\n"
      << "  dctool gdi sorttxt <game.gdi> [out.txt] [options]\n"
      << "  dctool gdi shrink <game.gdi> [out-dir] [--keep-backup|--no-backup] [--json]\n"
      << "  dctool gdi fix <game.gdi> <out.gdi>\n"
      << "  dctool gdi to-iso <game.gdi> <out.iso>\n";
}

void print_gdi_action_help(const std::string& action) {
  if (action == "extract") {
    std::cout
        << "Usage: dctool gdi extract <game.gdi> <out-dir> [options]\n\n"
        << "Extracts the full ISO9660 filesystem from the GD-ROM data track.\n\n"
        << "Options:\n"
        << "  --sorttxt      Also write sorttxt.txt into <out-dir>\n"
        << "  --bootsector   Also extract IP.BIN into <out-dir>\n"
        << "  --json         Print one JSON result object\n";
  } else if (action == "sorttxt") {
    std::cout
        << "Usage: dctool gdi sorttxt <game.gdi> [out.txt] [options]\n\n"
        << "Generates sorttxt.txt for the disc's burn order. Writes to stdout\n"
        << "when no output file is given.\n\n"
        << "Options:\n"
        << "  --crit=<ex_loc|size|name>  Sort criterion (default: ex_loc)\n"
        << "  --prefix=<path>            Path prefix (default: data)\n"
        << "  --dummy=<name>             Dummy filename appended last (default: 0.0)\n"
        << "  --spacer=<n>               Importance step (default: 1)\n"
        << "  --biggest-outer            Biggest files at the disc's outer edge\n"
        << "  --smallest-outer           Smallest files at the disc's outer edge\n";
  } else if (action == "shrink") {
    std::cout
        << "Usage: dctool gdi shrink <game.gdi> [out-dir] [options]\n\n"
        << "Rewrites the dump with dummy low-density tracks and 2048-byte ISO\n"
        << "data tracks, dropping the widest run of blank sectors between the\n"
        << "directory records and the final data track. File data keeps its\n"
        << "original LBA, so files that live in track03 survive. Shrinking in\n"
        << "place backs everything up to <name>.bak first.\n\n"
        << "Options:\n"
        << "  --keep-backup   Keep the .bak files (default when in place)\n"
        << "  --no-backup     Do not create .bak files\n"
        << "  --erase-backup  Delete the .bak files after a successful shrink\n"
        << "  --json          Print one JSON result object\n";
  } else if (action == "fix") {
    std::cout
        << "Usage: dctool gdi fix <game.gdi> <out.gdi>\n\n"
        << "Rewrites the GDI track listing in canonical form (recomputed count,\n"
        << "normalised spacing and quoting, validated LBA 45000 data track).\n";
  } else if (action == "to-iso") {
    std::cout
        << "Usage: dctool gdi to-iso <game.gdi> <out.iso>\n\n"
        << "Merges every GDI track into a single 2048-byte/sector ISO while\n"
        << "preserving the disc's absolute LBA layout.\n";
  } else {
    print_gdi_help();
  }
}

int command_gdi(const std::vector<std::string>& args) {
  if (args.size() < 2) return fail("gdi needs a subcommand");
  const std::string& action = args[1];
  const bool json = has_flag(args, "--json");

  if (action == "--help" || action == "-h" || action == "help") {
    print_gdi_help();
    return 0;
  }
  if (has_flag(args, "--help") || has_flag(args, "-h")) {
    print_gdi_action_help(action);
    return 0;
  }

  if (action == "info") {
    if (args.size() < 3) return fail("gdi info needs a .gdi path");
    const dctool::GdiFormat format = dctool::detect_gdi_format(args[2]);
    if (format.conversion || format.legacy_redump) {
      std::cerr << "dctool: warning: " << format.reason << "\n";
    }
    const std::string json_text = dctool::gdi_json(args[2]);
    const std::string output = option_value(args, "--output");
    if (!output.empty()) {
      std::ofstream out(dctool::from_utf8(output), std::ios::binary | std::ios::trunc);
      if (!out) return fail("cannot write " + output);
      out << json_text << "\n";
    }
    if (output.empty() || !has_flag(args, "--quiet")) {
      std::cout << json_text << "\n";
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
  if (action == "extract") {
    if (args.size() < 4) return fail("gdi extract needs <game.gdi> <out-dir>");
    dctool::GdiExtractOptions options;
    options.sorttxt = has_flag(args, "--sorttxt");
    options.bootsector = has_flag(args, "--bootsector");
    const auto result = dctool::gdi_extract(args[2], args[3], options);
    if (json) {
      std::cout << "{"
                << "\"success\":true,"
                << "\"output_dir\":" << dctool::json_string(args[3]) << ","
                << "\"files\":" << result.files << ","
                << "\"directories\":" << result.directories << ","
                << "\"bytes\":" << result.bytes << ","
                << "\"sorttxt\":" << dctool::json_bool(options.sorttxt) << ","
                << "\"bootsector\":" << dctool::json_bool(options.bootsector)
                << "}\n";
    } else {
      std::cout << "Extracted " << result.files << " files ("
                << result.directories << " directories, "
                << dctool::format_bytes(static_cast<int64_t>(result.bytes))
                << ") to " << args[3] << "\n";
    }
    return 0;
  }
  if (action == "sorttxt") {
    if (args.size() < 3) return fail("gdi sorttxt needs <game.gdi>");
    dctool::GdiSorttxtOptions options;
    if (option_present(args, "--crit")) options.crit = option_value(args, "--crit");
    if (option_present(args, "--prefix")) options.prefix = option_value(args, "--prefix");
    if (option_present(args, "--dummy")) options.dummy = option_value(args, "--dummy");
    if (option_present(args, "--spacer")) {
      try {
        options.spacer = std::stoi(option_value(args, "--spacer"));
      } catch (...) {
        return fail("--spacer must be an integer");
      }
    }
    if (has_flag(args, "--biggest-outer")) {
      options.crit = "ex_len";
    } else if (has_flag(args, "--smallest-outer")) {
      options.crit = "EX_LEN";
    }
    const std::string text = dctool::gdi_build_sorttxt(args[2], options);
    const std::string output = positional_arg(args, 3);
    if (output.empty()) {
      std::cout << text;
    } else {
      std::ofstream out(dctool::from_utf8(output), std::ios::binary | std::ios::trunc);
      if (!out) return fail("cannot write " + output);
      out.write(text.data(), static_cast<std::streamsize>(text.size()));
    }
    return 0;
  }
  if (action == "shrink") {
    if (args.size() < 3) return fail("gdi shrink needs <game.gdi>");
    dctool::GdiShrinkOptions options;
    options.out_dir = positional_arg(args, 3);
    options.backup = !has_flag(args, "--no-backup");
    options.erase_backup = has_flag(args, "--erase-backup");
    const auto result = dctool::gdi_shrink(args[2], options);
    if (json) {
      std::cout << "{"
                << "\"success\":true,"
                << "\"input_size\":" << result.input_size << ","
                << "\"output_size\":" << result.output_size << ","
                << "\"output\":" << dctool::json_string(result.output_gdi) << ","
                << "\"first_blank_sector\":" << result.first_blank_sector
                << ","
                << "\"first_file_sector\":" << result.first_file_sector << ","
                << "\"last_toc_sector\":" << result.last_toc_sector
                << "}\n";
    } else {
      const double saved =
          (static_cast<double>(result.input_size) -
           static_cast<double>(result.output_size)) / 1e6;
      const double percent =
          result.input_size == 0
              ? 0.0
              : 100.0 * (1.0 - static_cast<double>(result.output_size) /
                                   static_cast<double>(result.input_size));
      std::cout << "GDIshrink results on " << args[2] << ":\n"
                << "    Input:  "
                << dctool::format_bytes(static_cast<int64_t>(result.input_size))
                << "\n    Output: "
                << dctool::format_bytes(static_cast<int64_t>(result.output_size))
                << "\n"
                << "Saved " << dctool::format_bytes(static_cast<int64_t>(saved * 1e6))
                << ", or " << percent << "% smaller\n";
    }
    return 0;
  }
  if (action == "fix") {
    if (args.size() < 4) return fail("gdi fix needs <game.gdi> <out.gdi>");
    dctool::gdi_fix(args[2], args[3]);
    std::cout << "Repaired GDI: " << args[3] << "\n";
    return 0;
  }
  if (action == "to-iso") {
    if (args.size() < 4) return fail("gdi to-iso needs <game.gdi> <out.iso>");
    dctool::gdi_to_iso(args[2], args[3]);
    std::cout << "Wrote ISO: " << args[3] << "\n";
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
                << "\"files_overwritten\":" << result.files_overwritten << ","
                << "\"files_added\":" << result.files_added << ","
                << "\"xdelta_applied\":" << result.xdelta_applied << ","
                << "\"ipbin_replaced\":"
                << dctool::json_bool(result.ipbin_replaced) << ","
                << "\"ipbin_preserved\":"
                << dctool::json_bool(result.ipbin_preserved) << "}\n";
    } else {
      std::cout << "DCP applied to: " << args[4] << "\n"
                << "  xdelta patched: " << result.files_patched
                << ", overwritten: " << result.files_overwritten
                << ", added: " << result.files_added
                << ", IP.BIN: "
                << (result.ipbin_replaced ? "replaced"
                                          : (result.ipbin_preserved ? "preserved"
                                                                    : "unchanged"))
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
