# RetroBlast agent entry point

For user-facing instructions, menu explanations and tutorials, read
[README_AGENTS.md](README_AGENTS.md) first. It is the maintained menu and workflow
reference for this repository.

When changing a visible menu label, action, shortcut, default, conditional entry,
setup sequence or navigation behavior, update the affected reference sections and
tutorials in the same change. Update the main README if its description changes.

Verify both the rendering code (what the user sees) and input handler (what it
does). Source code wins if documentation is stale; correct the reference rather
than repeating outdated instructions. Core-generated options must be described as
conditional, with their source identified, rather than invented as universal rows.

Tutorials must identify the starting screen, prerequisites, exact visible labels,
input actions, expected result and relevant cancellation or data-retention
behavior. Use semantic actions such as “highlight LOAD and press OK”; page sizes
and conditional rows make fixed button-press counts unreliable. Controller OK,
Back and menu-hotkey bindings are configurable.

This documentation requirement does not add approval steps or require subagents.
