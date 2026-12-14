# gRPC Patches for N|Solid

This directory contains individual patches applied to the gRPC dependency for N|Solid-specific fixes.

## Patches

- **001-tls-certificate-watcher-scope.patch**: Makes the TLS channel security connector watch roots only on the root certificate provider and identities only on the identity certificate provider, so that renewing or repairing a client certificate doesn't log spurious root certificate errors
- **002-re2-pcre-cstdint.patch**: Adds the missing `<cstdint>` include to the vendored re2 `util/pcre.h`, which uses `int32_t` and fails to build on musl with GCC 13 or later

## Usage

`tools/dep_updaters/update-grpc.sh` keeps this directory and `apply-patches.sh` when it replaces `deps/grpc`, then applies the patches to the new sources. A patch that no longer applies stops the update.

The patches can also be applied using the `apply-patches.sh` script as a developer tool.
The script can be executed from either location:

- From the deps/grpc directory: `cd deps/grpc && ./apply-patches.sh`
- From the repository root: `deps/grpc/apply-patches.sh`

The script is idempotent - it can be run multiple times safely, as it will skip patches that are already applied and only apply those that aren't.

Patches mustn't change lines that an earlier patch adds or uses as context,
or that patch no longer reverse-applies and the script stops at it. Change
such lines in the earlier patch instead.

## Updating gRPC

1. Run `tools/dep_updaters/update-grpc.sh <version>`.
2. If a patch doesn't apply, the update stops there and the later patches
   aren't applied. `apply-patches.sh` can't apply them yet, because the
   index still holds the old sources. To finish the update:
   1. Stage the new sources: `git add -A deps/grpc`.
   2. Apply the failing patch by hand and regenerate it with
      `git diff -- <file> > deps/grpc/patches/<patch>`.
   3. Run `deps/grpc/apply-patches.sh` to apply the remaining patches.
3. Drop a patch once upstream includes its fix, and remove it from the
   list above.
