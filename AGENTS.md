# AGENTS.md - lmssh

lmssh is one static executable that carries OpenSSH's ssh, sftp, scp and ssh-keygen clients and lets lmscript `_lmcode_` programs drive them (C/C++, CMake).

## Relationships

```repo-map
repo: lmctl-ai/lmssh
depends_on: lmctl-ai/lmcode-cpp   # sdk.lock pin
```

## Start here

Read `durable-memory/index.md` first (60-second takeover, document map, SDK pin). Then `README.md`.

## Build and test

```sh
scripts/sync-deps.sh
scripts/build-openssh.sh
cmake -S . -B build && cmake --build build --parallel 4
./test.sh        # needs a throw-away sshd; LMSSH_REQUIRE_SSHD=1 makes a missing sshd a failure
```

## Rules for agents

- Do not edit `cpp/` schema/SDK pins (`sdk.lock`, `openssh.lock`) without reading `durable-memory/07-sdk-catalog.md`.
- Keep `durable-memory/` current when behavior changes; keep it Markdown only, no secrets, no transcripts.
- Never commit keys, credentials or build output. Do not edit CI unless asked.
