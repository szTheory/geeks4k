# Maintainer workflow

## Planning and public Git

The source repo ignores `.planning/`, `.local/` and `.gsd/`. Keep planning in a
separate checkout at `.planning/`. Project maintainers obtain its private
repository URL privately and can clone it into that directory in a fresh source
checkout. OpenGSD can read and write there with `commit_docs: false`. Save it
independently at useful checkpoints. Its seed includes a local save helper.
Review planning before backing it up. Keep credentials, ROMs, firmware, logs,
inventory and machine-specific records in `.local/` or outside both histories.

Install the public Git guards with `git config --local core.hooksPath .githooks`
from the source checkout. The commit guard checks the index. The push guard
checks the complete history of outgoing refs. The GitHub job checks history
without cloning the planning repo. These checks cover reserved paths including
a forced planning gitlink. Review content and staged diffs for sensitive data
in other locations, and keep local inputs out of release staging. CI can detect
a leak after a push, so run the local guards before sending refs. Avoid sweeping
ignored directories with `git clean -xdf`.

Full development and release checks should run from a public-only checkout
with synthetic or rights-cleared inputs. An owner-local gameplay run is a
separate manual check and can yield a minimized public regression without
publishing the original content or log.

## CI and releases

Pull requests run on Linux only. Branch protection should require the single
check named `required`. The `Platforms` workflow builds and tests on Linux, macOS
and Windows weekly when `main` has changed, and on request. The libretro tests need
a POSIX host, so Windows runs the machine tests and builds the core.

The local and release checks also need `xmllint` (the `libxml2-utils` package on
Debian/Ubuntu; macOS includes it) because `tools/check-consistency.sh` validates
the ES-DE snippet before the build. Install it in any container or image that
runs `tools/check.sh`.

Publish with `tools/publish-release.sh <tag> <notes file> <asset>...`. The order
is fixed. Push the release branch and open a pull request to `main`. Run the
platforms workflow on the release branch at the commit that will be tagged with
`gh workflow run platforms.yml --ref <branch>`, and wait for the pull request's
`Public history` run and the Platforms run to pass. Then tag the pull request's
head commit with `git tag v<version> <pr-head-sha>` and publish. Tag the pull
request's head, not a merge commit: the publish gate looks for a `pull_request`
run at the tagged commit, and a merge commit has no such run.

The gate refuses unless the Linux, macOS and Windows jobs passed for the tagged
commit, a pull request run of `Public history` passed for it, at least one
`.tar` asset is given, the tag is `v` followed by that commit's `VERSION`, each
`.tar` asset names that commit in its `BUILD.txt`, and each `.tar` asset has a
.sha256 sidecar that names that archive and matches its digest. Pass the sidecar
as an asset or leave it next to the archive; the gate accepts either and
uploads it with the release.
