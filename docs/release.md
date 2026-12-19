# Releasing

Same system as pressto and ennio: `release-it` on your computer makes the version, GitHub Actions takes it to npm with no password stored anywhere, and you approve it.

## A release

1. `bun run release` (a beta: `bun run release --preRelease=beta`). It runs the tests, changes the version, commits `chore: release <version>`, tags and pushes, and writes the GitHub release.
2. Approve the `release` environment in the Actions run. It publishes.

Commits named `feat:` and `fix:` end up in the release notes. A beta goes to the `beta` tag on npm and never takes `latest`.

## The link between GitHub and npm

Made on 2026-12-19, after the first beta left from a computer (npm links only packages that exist). To make it again, with npm 11.15 or newer:

```sh
npm trust github fryfish --file release.yml --repo enzomanuelmangano/fryfish --env release --allow-publish
```

**npm forgets a new link if nothing goes out through it within 2 days.**
