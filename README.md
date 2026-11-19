# lmssh

**Documentation:** [Quick reference](https://www.lmctl.com/tools/lmssh/) · [LLM skill](https://www.lmctl.com/tools/lmssh/skill.html) · [Guide](https://www.lmctl.com/tools/lmssh/guide.html) · [Reference](https://www.lmctl.com/tools/lmssh/reference.html)

**lmssh is one static executable that carries OpenSSH's `ssh`, `sftp`, `scp` and `ssh-keygen` clients and lets scripts drive them.** It is built for automation: write an [lmscript](https://lmctl.com/tools/lmscript/skill.html) `_lmcode_` program that runs commands on a fleet, moves files, rotates keys or signs artifacts, compile it with the compiler-library fixture tool, and run it with `lmssh --lmcode`. No OpenSSH installation, no libraries, nothing else to deploy.

[![CI](https://github.com/lmctl-ai/lmssh/actions/workflows/ci.yml/badge.svg)](https://github.com/lmctl-ai/lmssh/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)

It is **not a replacement for OpenSSH**. There is no server (`sshd`), no agent, and the scripting API does not mirror the command-line options. For interactive use the original programs are still there, with their original options, unchanged:

```sh
lmssh ssh -p 2222 -J bastion user@host      # the real ssh
lmssh sftp user@host                        # the real sftp
lmssh scp -r build/ user@host:/srv/app/     # the real scp
lmssh ssh-keygen -t ed25519 -f ~/.ssh/id    # the real ssh-keygen
```

Invoked through a symlink named `ssh`, `sftp`, `scp` or `ssh-keygen`, the executable behaves as that program. `sftp` and `scp` use the same executable as their `ssh` transport, and `ProxyJump` works the same way.

## Security note (0.1.1)

`lmssh` 0.1.0 passed script-supplied remote paths to `sftp` and `scp` with incomplete quoting: a path containing a newline or carriage return could inject extra SFTP batch commands, and glob characters (`* ? [ ]`) were expanded by OpenSSH on downloads. 0.1.1 rejects control characters in paths, neutralizes glob characters, ends options with `--`, and prefixes ambiguous local names; upgrade if your scripts pass paths they did not write themselves.

## Install lmctl in a private prefix

The executable prompt recipe runs through [lmctl](https://lmctl.com), the core tool of the lmctl family. Install it in a repository-local prefix:

```bash
npm install --prefix ./.lmctl --no-save --package-lock=false @lmctl-ai/lmctl@latest
PATH="$PWD/.lmctl/node_modules/.bin:$PATH" lmctl --help
```

## Gallery

| **Fleet execution** | **Atomic file deployment** | **Known hosts inventory** |
| --- | --- | --- |
| <img src="docs/images/fleet-check.png" width="290" alt="fleet-check"> | <img src="docs/images/deploy-file.png" width="290" alt="deploy-file"> | <img src="docs/images/known-hosts.png" width="290" alt="known-hosts"> |
| Parallel command execution across a server fleet with aggregate reporting.<br>[compile-only lmcode source](examples/fleet-check.lms) | SFTP upload, sha256 checksum verification, and atomic file replacement.<br>[compile-only lmcode source](examples/deploy-file.lms) | Query known_hosts inventory and detect unverified endpoints.<br>[compile-only lmcode source](examples/known-hosts.lms) |

| **Key signing & verification** | **CA & certificate issuance** | **lmssh CLI & Schema** |
| --- | --- | --- |
| <img src="docs/images/sign-verify.png" width="290" alt="sign-verify"> | <img src="docs/images/issue-cert.png" width="290" alt="issue-cert"> | <img src="docs/images/lmssh-cli.png" width="290" alt="lmssh-cli"> |
| Cryptographic file signing with SSH Ed25519 keys and tamper validation.<br>[compile-only lmcode source](examples/sign-verify.lms) | Generate Certificate Authority, user keys, and issue SSH certificates.<br>[compile-only lmcode source](examples/issue-cert.lms) | Embedded OpenSSH 10.6p1 suite and strongly typed lmcode schema.<br>`lmssh --version && lmssh ssh -V` |

## A script

```
# fleet-check.lms — compile-only lmcode source; run the generated program with lmssh
program = _lmcode_ schema="schema/lmssh.host.json";
let hosts = str_list().add("web1").add("web2").add("db1");
ssh.parallel(16).timeout(60);
let results = ssh.each(hosts, "systemctl is-active nginx");
for (i in range(0, results.len())) {
  let r = results.at(i);
  if (!r.ok()) { report.add("down", r.dest(), r.status(), str_trim(r.stderr())); }
}
report.print();
report.fail_if_any();
end _lmcode_
```

```sh
lmssh --lmcode examples/compiled/fleet-check.dslb        # run; exit 0 ok, 3 run/load error, 4 the script's own verdict
lmssh --dry-run --lmcode examples/compiled/fleet-check.dslb   # print every ssh/scp/sftp/ssh-keygen command, run none
lmssh --lmcode job.dslb -- arg1 arg2   # script arguments, read with io.args()
```

The checked-in `.dslb` files are compiler-library outputs for the compile-only
sources. Maintainers can regenerate one with a current mono build:
`LMCODE_COMPILER_MODULE=/path/to/mono/lmscript/dist/dsl.js node scripts/compile-lmcode-fixture.mjs examples/fleet-check.lms examples/compiled/fleet-check.dslb`.

The API covers sessions (`exec`, `output`, `put`, `get`, `put_dir`, `get_dir`, `cat`, `write`, `ls`, `exists`, `mkdir`, `rm`, `rename`, raw `sftp` batches), parallel fan-out over many hosts, jump hosts, connection reuse, timeouts, password and passphrase prompts, key generation, fingerprints, certificates, signatures, `known_hosts` maintenance, and a small `io` and `report` toolbox. See [durable-memory/04-api.md](durable-memory/04-api.md) for the reference and [examples/](examples/) for compile-only lmcode sources.

### Standard REST Endpoints and Stateless CLI in `lmcode`

Because `lmssh` embeds the canonical `lmcode` standard library (`lmcode_std_v3`, 226 signatures), scripts can also define REST endpoints (`RestGet`, `RestPost`, `RestPut`, `RestDelete`, `RestPatch`, `RestHead`, `RestOptions`, `RestHandler`) and stateless CLI commands/options (`CliCommand`, `CliOption`) with `@"..."` path annotations and dispatch them via `rest_serve()`, `rest_route(...)`, `rest_config(...)`, or `rest_cli(args)`:

```lms
program = _lmcode_ schema="schema/lmssh.host.json";
  @"--comment"
  fn opt_comment(x: RestExchange) -> void implements CliOption {
    x.set("comment", x.query("comment"));
  }

  @"keygen"
  fn cmd_keygen(x: RestExchange) -> void implements CliCommand {
    let dir = io.temp_dir();
    let k = keys.generate(dir + "/rest-key", x.body(), x.get("comment"), "");
    x.send(k.type() + ":" + k.comment() + ":" + str(k.bits()));
  }

  @"/keys/ed25519"
  fn get_ed25519(x: RestExchange) -> void implements RestGet {
    let dir = io.temp_dir();
    let k = keys.generate(dir + "/get-key", "ed25519", "rest@lmssh", "");
    x.json("{\"type\":\"" + k.type() + "\",\"bits\":" + str(k.bits()) + "}");
  }

  rest_config("session", "global");
  io.print("cli_out=" + rest_cli(str_split("--comment=cli@lmssh keygen -- ed25519", " ")));
  io.print("get_out=" + rest_cli(str_split("/keys/ed25519", " ")));
end _lmcode_
```

The prompt recipe uses the pure `args_parse` option parser. Use an lmscript
compiler that includes `args_parse` support; older published compiler versions
do not recognize that function.

## Short host prompts

The [prompt recipe](recipes/set-prompt.lms) configures interactive Bash using
the existing SSH alias and strict host-key checking:

```bash
lmctl recipes/set-prompt.lms web1 web1 expected-kernel-hostname
lmctl recipes/set-prompt.lms web1 web1 expected-kernel-hostname --apply
```

It produces prompts such as `web1:~/repos$`, preserves the rest of `.bashrc`,
keeps private backups, and verifies the result in a fresh shell. The reusable
function `set_host_prompt(destination, label, expected_hostname, apply)` lets
fleet scripts configure each host with one parameterized call. See the
[recipe guide](recipes/README.md). Remote prerequisites are Python 3 and
Bash 4.4+; existing shells pick up changes after `source ~/.bashrc` or reconnecting.
The prompt source uses `args_parse`, which is present on mono main but not yet in
the currently published npm compiler. The inner f-string example uses the same
mono-main compiler feature. Both source forms are checked with mono main; the
current npm test gate checks the pinned bytecode and skips only those source
checks until the feature release is available.

## How it works

The four OpenSSH client programs are compiled from a pinned `openssh-portable` tag with each `main()` renamed, and linked into one image together with OpenSSL's libcrypto, zlib and the [lmcode-cpp](https://github.com/lmctl-ai/lmcode-cpp) bytecode VM. A script step such as `session.exec(...)` forks a child, runs the real `ssh` code in it, and collects stdout, stderr and the exit status through pipes — so OpenSSH keeps its own behaviour (`exit()` calls, global state, `ssh_config`, `known_hosts`, multiplexing) and the script only sees results. Details: [durable-memory/](durable-memory/index.md).

## Install

Download the binary for your platform from the [releases page](https://github.com/lmctl-ai/lmssh/releases) and put it on your `PATH`:

| Asset | Notes |
| --- | --- |
| `lmssh-linux-x64`, `lmssh-linux-arm64` | fully static (musl); run on any Linux, including containers with no libc |
| `lmssh-macos-arm64`, `lmssh-macos-x64` | link only Apple system libraries |

Windows is not supported: OpenSSH-portable does not build there.

Build from source (needs cmake, a C/C++ toolchain, autoconf and automake, static OpenSSL and zlib):

```sh
scripts/sync-openssh.sh          # fetch the pinned OpenSSH source into third_party/
cmake -S . -B build -G Ninja && cmake --build build
./test.sh                        # 29 checks, including a throw-away sshd on 127.0.0.1
scripts/docker-build.sh          # the fully static musl build, in an Alpine container
```

## What it leaves out

No server, agent (`ssh-add`, `ssh-agent`), `ssh-keyscan`, PKCS#11 or FIDO/security-key support, GSSAPI/Kerberos, PAM, or libedit line editing in `sftp`. Password and passphrase answers are handed to OpenSSH through `SSH_ASKPASS`, and unknown host keys are never accepted unless the script says `strict_host_key("accept-new")` (or `"no"`).

## License

lmssh-authored code is MIT licensed; see [LICENSE](LICENSE). The bundled OpenSSH, OpenSSL, zlib and runtime libraries keep their own permissive licences: see [THIRD_PARTY_NOTICES](THIRD_PARTY_NOTICES), which carries the upstream notices that binary redistribution requires.

lmssh is a derived work of OpenSSH and is not affiliated with or endorsed by the OpenSSH project. Made by **Lattice Systems LLC**.

Maintainer fixture compilation uses the lmscript body-compilation layer, including
formatted strings, rather than passing a raw `.lms` body to the standalone lmcode
compiler. `scripts/compile-lmcode-fixture.mjs` reconstructs only the selected block
and retains its physical line positions; unrelated outer statements are not run.
The two formatted sources keep their complete pinned bytecode. The source-compiler
regression in `scripts/test-body-expansion.py` checks both that parity and isolation.
