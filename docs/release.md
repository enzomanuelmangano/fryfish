# Releasing

Same system as pressto and ennio: `release-it` on your computer makes the version, GitHub Actions takes it to npm with no password stored anywhere, and you approve it.

## A release

1. `bun run release` (a beta: `bun run release --preRelease=beta`). It runs the tests, changes the version, commits `chore: release <version>`, tags and pushes, and writes the GitHub release.
2. Approve the `release` environment in the Actions run. It publishes.

Commits named `feat:` and `fix:` end up in the release notes. A beta goes to the `beta` tag on npm and never takes `latest`.

## Once, before the first one

A trusted publisher can only be added to a package that exists, so the first version leaves from a computer. The last command needs npm 11.15 or newer; the same form is on npmjs.com, Settings, Trusted Publisher.

```sh
npm login
bun run build && npm publish
npm trust github fryfish --file release.yml --repo enzomanuelmangano/fryfish --env release --allow-publish
```

**npm forgets the trusted publisher if nothing goes out through it within 2 days.** Add it right before the second release, or add it again.
