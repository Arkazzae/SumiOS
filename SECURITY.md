# Security

Report a vulnerability [privately on GitHub](https://github.com/Arkazzae/SumiOS/security/advisories/new), please not in a public issue. This is a hobby project run by one person, so expect an answer within a week or so, not within an hour.

Especially interesting:

- installing a system update that was not signed by the project,
- reading saved Wi-Fi passwords over the network,
- taking over the device through a file, a package or a source in the store.

**Not a vulnerability: an installed app can do anything.** Apps run as native code with full access to the device. The store offers only apps of the official source, but the release system also starts any package you put on the card. [Trust](docs/apps.md#trust) has the details.

Only the latest release gets fixes.
