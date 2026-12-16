# Contributing to FossDive

Thanks for taking the time to help. Please read these short rules first.

## Reporting bugs

Open an issue and include:

- your Linux distribution and desktop (X11 or XWayland) and the output of
  `fossdive --status`;
- what you did (the exact command or JSON request line);
- what you expected and what happened;
- the error code and message, and a screenshot if it helps.

## Pull requests

1. Fork the repository and create a branch from `main`.
2. Keep changes small and focused. One fix or feature per pull request.
3. Follow the existing style:
   - C17, compiled with `-Wall -Wextra -Wpedantic -Wshadow -Werror`;
   - public headers live in `include/fossdive/`, internal ones in `src/`;
   - use the existing helpers (errors, logger, memory, strings);
   - do not add a new library dependency without a good reason.
4. Add or update tests under `tests/` for behaviour changes.
5. Run the tests before you push:

   ```sh
   make -j4
   make test
   ```

   On a headless machine:

   ```sh
   xvfb-run -a -s "-screen 0 1280x800x24" make test
   ```

6. Update `CHANGELOG.md` under `Unreleased` for user-visible changes, and update
   the docs in `docs/` when options, actions or defaults change.
7. Write a short commit message that says why the change is needed.

## Code of conduct

Be respectful. No harassment, no personal attacks, no spam. Keep discussions
on topic and assume good faith.

## Security

FossDive injects real mouse and keyboard input and can control windows. If you
find a way to bypass the permission prompt, the close confirmation, the
`allow_input` / `allow_window_control` limits, or the virtual-cursor isolation,
report it privately to the maintainer instead of opening a public issue.

## Releasing

Maintainers: see [docs/PUBLISHING.md](docs/PUBLISHING.md) for the repository
setup, the release workflow and the draft release checklist.
