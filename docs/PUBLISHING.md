# Publishing on GitHub

This folder is already a git repository with a `main` branch, an initial
commit and a `v1.0.0` tag. The prebuilt release files sit in `dist/` (ignored
by git). They are release assets, not repository files.

> The README badges and clone URL use the GitHub account `XPDevs`. If your
> account or repository name is different, search and replace `XPDevs/FossDive`
> in `README.md` and `.github/workflows/ci.yml` before you publish.

## 1. Create the repository on GitHub

1. Open <https://github.com/new>.
2. **Repository name:** `FossDive`
3. **Description:** `Free and open-source desktop-control framework for external agents, written in pure C.`
4. Choose **Public**.
5. Do **not** tick "Add a README", "Add .gitignore" or "Choose a license" —
   the repository already contains them.
6. Click **Create repository**.

## 2. Upload the files

### Option A: with git (recommended)

From this folder:

```sh
git remote add origin https://github.com/XPDevs/FossDive.git
git push -u origin main
git push origin v1.0.0
```

Pushing the tag starts the **Release** workflow. It builds the binary, creates
the archive, and opens a **draft release** with the archive and checksum
attached. Review it under **Releases → Drafts** and click **Publish release**.

### Option B: with the GitHub website

1. On the empty repository page click **uploading an existing file**.
2. Drag the files and folders **except** `build/` and `dist/` (both are in
   `.gitignore`): `src/`, `include/`, `tests/`, `docs/`, `scripts/`,
   `.github/`, `Makefile`, `README.md`, `LICENSE`, `CONTRIBUTING.md`,
   `CHANGELOG.md`, `.gitignore`.
3. Commit the upload to `main`.
4. Create the tag: **Releases → Draft a new release → Choose a tag →** type
   `v1.0.0` **→ Create new tag: v1.0.0 on publish**.

Without git you must also upload the prebuilt archive by hand (step 3 below).

## 3. Publish the draft release by hand

If the workflow did not run (or you used option B):

1. Go to **Releases → Draft a new release**.
2. **Choose a tag:** `v1.0.0` (create it on `main`).
3. **Release title:** `FossDive 1.0.0`.
4. Copy the whole body of [`docs/RELEASE_NOTES.md`](RELEASE_NOTES.md) into the
   description box.
5. Upload these files from `dist/` as release assets:

   | File | What it is |
   | --- | --- |
   | `fossdive-1.0.0-linux-x86_64.tar.gz` | Prebuilt binary, install script, docs and license |
   | `SHA256SUMS` | SHA-256 checksum of the archive |

6. Click **Save draft**, check the text and files, then **Publish release**.

## 4. Rebuild the prebuilt archive locally

```sh
make -j4
sh scripts/package-release.sh
```

The script writes `dist/fossdive-<version>-linux-x86_64.tar.gz` and
`dist/SHA256SUMS`. To bump the version, change `FOSSDIVE_VERSION` in
`include/fossdive/fossdive.h`, update `CHANGELOG.md` and `docs/RELEASE_NOTES.md`,
commit, then tag `vX.Y.Z`.

## Release checklist

- [ ] CI is green on `main` (`make test`).
- [ ] `CHANGELOG.md` has an entry for the version.
- [ ] `FOSSDIVE_VERSION` in `include/fossdive/fossdive.h` matches the tag.
- [ ] `docs/RELEASE_NOTES.md` is up to date.
- [ ] `dist/` has the new `.tar.gz` and `SHA256SUMS` (`sh scripts/package-release.sh`).
- [ ] The draft release has the two assets and the notes.
- [ ] Publish the release.
