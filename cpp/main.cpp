#include "dslvm.hpp"
#include "stdlib/invocation.hpp"
#include "stdlib/result_contract.hpp"
#include "host.hpp"
#include "runner.hpp"
#include "schema_embedded.hpp"
#include "tools.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

const char *kUsage =
    "usage: lmssh --version | --lmcode-schema [--json] | --lmcode-signatures | [--dry-run] --lmcode FILE [FILE ...] [-- ARG ...]\n"
    "       lmssh ssh|sftp|scp|ssh-keygen [OPENSSH OPTIONS ...]   the original OpenSSH clients, unchanged\n"
    "       (also run when this executable is invoked as ssh, sftp, scp or ssh-keygen)\n"
    "automation: compile an lmscript _lmcode_ program against `lmssh --lmcode-schema --json`, then run it with --lmcode.\n";

bool is_tool_name(const std::string &name, lmssh_tool &tool) {
  if (name == "ssh") tool = LMSSH_SSH;
  else if (name == "sftp") tool = LMSSH_SFTP;
  else if (name == "scp") tool = LMSSH_SCP;
  else if (name == "ssh-keygen" || name == "keygen") tool = LMSSH_KEYGEN;
  else return false;
  return true;
}

std::string base_name(const char *path) {
  std::string p = path ? path : "";
  auto slash = p.find_last_of('/');
  return slash == std::string::npos ? p : p.substr(slash + 1);
}

// SSH_ASKPASS helper: ssh runs this executable as `<self> "<prompt>"` and reads the answer from stdout.
int askpass(const std::string &prompt) {
  const char *secret = getenv("LMSSH_ASKPASS_SECRET");
  if (prompt.find("(yes/no") != std::string::npos) {
    std::puts("no");  // never trust an unknown host key unattended: set strict_host_key("accept-new") to allow it
    return 0;
  }
  std::puts(secret ? secret : "");
  return 0;
}

}  // namespace

int main(int argc, char **argv) {
  static std::string self = lmssh::self_executable(argc > 0 ? argv[0] : nullptr);
  lmssh_set_self(self.c_str());
  lmssh_tool tool;

  // Invoked as ssh/sftp/scp/ssh-keygen (a symlink or copy): behave exactly like that program.
  if (argc > 0 && is_tool_name(base_name(argv[0]), tool) && base_name(argv[0]) != "keygen")
    return lmssh_run_tool(tool, argc, argv);
  if (argc == 2 && getenv("LMSSH_ASKPASS_SECRET") && argv[1][0] != '-' && !is_tool_name(argv[1], tool))
    return askpass(argv[1]);
  if (argc >= 2 && argv[1][0] == '-' && argv[1][1] != '-') {
    // Not a lmssh option: this is the ssh transport that sftp, scp and ProxyJump start from this executable.
    return lmssh_run_tool(LMSSH_SSH, argc, argv);
  }
  const std::string command = argc >= 2 ? argv[1] : "";
  if (argc >= 2 && is_tool_name(command, tool)) return lmssh_run_tool(tool, argc - 1, argv + 1);

  lmssh::Host host;
  dslvm::Registry reg;
  lmssh::register_host(reg, host);

  if (argc == 2 && command == "--version") {
    std::cout << "lmssh " LMSSH_VERSION "\n";
    return std::cout ? 0 : 4;
  }
  if (argc >= 2 && command == "--lmcode-schema") {
    if (argc == 2) {
      std::cout << lmssh::schema_summary(reg);
      return std::cout ? 0 : 4;
    }
    if (argc == 3 && std::string(argv[2]) == "--json") {
      std::cout.write(reinterpret_cast<const char *>(lmssh::embedded_schema),
                      static_cast<std::streamsize>(lmssh::embedded_schema_size));
      return std::cout ? 0 : 4;
    }
    std::cerr << kUsage;
    return 2;
  }
  if (argc == 2 && command == "--lmcode-signatures") {
    for (const auto &signature : reg.signatures()) std::cout << signature << "\n";
    return 0;
  }

  int files_at = 2;
  bool dry = argc >= 2 && command == "--dry-run";
  if (dry) files_at = 3;
  if (argc <= files_at || std::string(argv[files_at - 1]) != "--lmcode") {
    std::cerr << kUsage;
    return dslvm::failure_frame("cli", dslvm::Error("CLI_USAGE", "expected [--dry-run] --lmcode FILE [FILE ...]"));
  }
  // Validate the whole invocation before any block can touch a remote machine.
  int end = files_at;
  std::vector<std::string> files;
  for (; end < argc && std::string(argv[end]) != "--"; end++) {
    if (std::string(argv[end]).empty() || std::string(argv[end]).rfind("--", 0) == 0) {
      std::cerr << kUsage;
      return dslvm::failure_frame("cli", dslvm::Error("CLI_USAGE", "invalid program file argument"));
    }
    files.push_back(argv[end]);
  }
  if (files.empty()) {
    std::cerr << kUsage;
    return dslvm::failure_frame("cli", dslvm::Error("CLI_USAGE", "expected at least one program file"));
  }
  for (int i = end + 1; i < argc; i++) host.script_args.push_back(argv[i]);

  std::optional<dslvm::InvocationResults> holder;
  try {
    if (dry && !std::getenv("LMCODE_INVOCATION_FILE")) holder.emplace(dslvm::InvocationResults::from_command(files, true));
    else holder.emplace(dslvm::InvocationResults::from_command(files));
  } catch (const dslvm::Error &error) {
    std::cerr << kUsage;
    return dslvm::failure_frame("cli", error);
  }
  auto &results = *holder;
  if (dry && !results.dry()) {
    std::cerr << kUsage;
    return dslvm::failure_frame("cli", dslvm::Error("CLI_USAGE", "--dry-run contradicts real-mode invocation metadata"));
  }
  lmssh::set_dry_run(results.dry());

  const std::string schema(reinterpret_cast<const char *>(lmssh::embedded_schema), lmssh::embedded_schema_size);
  dslvm::Context context;
  context.set("ssh", &host.defaults);
  context.set("keys", &host);
  context.set("io", &host);
  context.set("report", &host.report);
  dslvm::ResultContract contract;
  try {
    contract = dslvm::ResultContract::from_schema(schema);
  } catch (const dslvm::Error &error) {
    results.fail(std::nullopt, "load", error);
    return results.write_frame(std::cout);
  }
  // Load and verify every file first: a missing or corrupt later file must not leave earlier blocks half-run.
  std::vector<std::pair<size_t, dslvm::Program>> programs;
  for (const auto &part : results.registrations()) {
    try {
      programs.emplace_back(part.index, dslvm::Program::load(dslvm::read_file(part.file), schema, reg));
    } catch (const dslvm::Error &error) {
      results.fail(part.index, "load", error);
      return results.write_frame(std::cout);
    } catch (const std::exception &error) {
      results.fail(part.index, "load", dslvm::Error(error.what()));
      return results.write_frame(std::cout);
    }
  }
  for (auto &[index, program] : programs) {
    try {
      results.select(index, reg, contract);
      program.run(context, reg);
      results.complete(index);
    } catch (const dslvm::Error &error) {
      host.shutdown();
      results.fail(index, error.code == "APP_FAIL" ? "app" : "run", error);
      break;
    } catch (const std::exception &error) {
      host.shutdown();
      results.fail(index, "run", dslvm::Error(error.what()));
      break;
    }
  }
  host.shutdown();
  return results.write_frame(std::cout);
}
