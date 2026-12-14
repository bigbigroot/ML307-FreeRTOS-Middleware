# GitHub Issues

Use gh for specs and tickets. Verify bigbigroot/ML307-FreeRTOS-Middleware with `gh repo view --json nameWithOwner` before publishing.

- Publish with `gh issue create`. Link tickets with `--parent` and `--blocked-by`. If unavailable, record `Part of #N` and `Blocked by: #N` in the body.
- Use `gh issue list` and `gh issue view`. Start only when all blockers are closed. Apply labels with `gh issue edit`.
- Explain the resolution with `gh issue comment` before `gh issue close`.

**PRs as a request surface: no.**
