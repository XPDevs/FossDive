# Security Policy

## Reporting a vulnerability

Report security issues privately through the GitHub Security Advisory tab of
the repository, or contact the maintainers directly. Do not open a public issue
for a vulnerability that could let a local program bypass the permission
prompts or escape the intended desktop-control limits.

Please include the FossDive version, the backend (X11 or Wayland), the
configuration, and a short reproduction.

## Security model

FossDive is a local desktop-control tool. It does not listen on a network
socket. The agent process that starts `fossdive` or `fossdive --session` is
trusted to send actions; the user is protected by:

- configuration switches (`allow_input`, `allow_window_control`, `allow_close`,
  `require_confirmation_close`, `allow_launch`);
- on-screen Allow/Deny prompts for explicit `approval`, `request_permission`,
  sensitive window keywords, always-prompt windows and the configured
  `permission_policy`;
- the optional JSONL audit log (`audit_log`), written with mode 0600.

Permission prompts are a safety feature, not a sandbox. A process with the same
user account can still control the X11 display or the Wayland session directly.
Run untrusted agents in a separate account or sandbox, and keep
`permission_policy = strict` when the agent should ask before every sensitive
action.

The Wayland backend uses xdg-desktop-portal. The portal shows its own system
permission dialog for remote desktop input and screenshots; FossDive cannot
bypass that dialog. Clipboard access on Wayland uses `wl-copy` and `wl-paste`
from `wl-clipboard`.

`launch_app` and `open_url` do not use a shell. `open_url` accepts only
`http://`, `https://` and `mailto:` URLs. Set `allow_launch = false` to disable
both actions.

## Supported versions

Security fixes are applied to the latest release and the `main` branch.
