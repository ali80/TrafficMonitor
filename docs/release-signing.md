# Release signing for the in-app updater

The in-app updater (`TrafficMonitor/AppUpdater.cpp`) reads `update.xml` from the latest GitHub
release. That file says which zip to download and what its SHA-256 is. The full edition runs
elevated, so whoever can publish a release could get admin code execution on every user's
machine. The SHA-256 in `update.xml` only catches corrupt downloads: it comes from the same
release as the zip.

To close that gap, every release also has a file **`update.xml.sig`**: a signature over the exact
bytes of `update.xml`, made with the project's private key. The app checks it against a public
key compiled into the program. If the signature is missing or does not verify, the app treats the
update check as failed and never parses `update.xml`.

| | |
|---|---|
| Algorithm | RSA-PSS, SHA-256, MGF1-SHA-256, 32-byte salt |
| Key | RSA, at least 2048 bits (3072 recommended) |
| Private key | GitHub Actions secret `UPDATE_SIGNING_KEY` (PEM, PKCS#8 `BEGIN PRIVATE KEY` or PKCS#1 `BEGIN RSA PRIVATE KEY`) |
| Public key | `UPDATE_SIGNING_PUBLIC_KEYS` in `TrafficMonitor/AppUpdater.cpp` (PEM `BEGIN PUBLIC KEY`) |
| Signature file | `update.xml.sig`, raw signature bytes (384 bytes for a 3072-bit key) |
| Verified with | Windows CNG (`BCryptImportKeyPair` + `BCryptVerifySignature`), no extra libraries |

## One-time setup

Do this once, on a machine you trust. Never commit the private key.

### 1. Generate the key pair

With OpenSSL (Git for Windows includes it as `openssl`):

```powershell
openssl genpkey -algorithm RSA -pkeyopt rsa_keygen_bits:3072 -out update-signing.pem
openssl pkey -in update-signing.pem -pubout -out update-signing-public.pem
```

Or with PowerShell 7.4 or later (not Windows PowerShell 5.1):

```powershell
$rsa = [System.Security.Cryptography.RSA]::Create(3072)
[IO.File]::WriteAllText("$PWD\update-signing.pem", $rsa.ExportPkcs8PrivateKeyPem())
[IO.File]::WriteAllText("$PWD\update-signing-public.pem", $rsa.ExportSubjectPublicKeyInfoPem())
```

`update-signing.pem` is the private key. `update-signing-public.pem` is the public key.

### 2. Store the private key as the repository secret

On GitHub: **Settings → Secrets and variables → Actions → New repository secret**. Name it
`UPDATE_SIGNING_KEY` and paste the whole contents of `update-signing.pem`, including the
`-----BEGIN/END PRIVATE KEY-----` lines.

Or with the GitHub CLI:

```powershell
Get-Content update-signing.pem -Raw | gh secret set UPDATE_SIGNING_KEY --repo ali80/TrafficMonitor
```

Then move `update-signing.pem` to offline storage, such as a password manager or an encrypted
USB stick, and delete the working copy. Without it you can't sign releases that existing
installations will accept (see "Lost or leaked key" below).

### 3. Put the public key in the source

Turn the public key into C++ string-literal lines:

```powershell
Get-Content update-signing-public.pem | ForEach-Object { "    `"$_\n`"" }
```

In `TrafficMonitor/AppUpdater.cpp`, replace the placeholder entry in `UPDATE_SIGNING_PUBLIC_KEYS`
(the three lines containing `REPLACE_WITH_UPDATE_SIGNING_PUBLIC_KEY`) with that output, and put
a `,` after the last line. Also delete the two `PLACEHOLDER` comment lines above it. The result
looks like this:

```cpp
static const char* const UPDATE_SIGNING_PUBLIC_KEYS[] =
{
    "-----BEGIN PUBLIC KEY-----\n"
    "MIIBojANBgkqhkiG9w0BAQEFAAOCAY8AMIIBigKCAYEA...\n"
    ...
    "-----END PUBLIC KEY-----\n",
};
```

Commit this change. Builds that still have the placeholder fail every update check with
"No update signing key is configured in this build".

## What the release job does

On a `v*` tag, the "Check version and generate update.xml" step in
`.github/workflows/main.yml` does this:

1. Fails right away if the `UPDATE_SIGNING_KEY` secret is empty or not set.
2. Writes `dist/update.xml` and signs its exact bytes (`RSA.SignData` with
   `RSASignaturePadding.Pss`, which uses a salt as long as the hash: 32 bytes). The signature is
   saved to `dist/update.xml.sig`, which the next step uploads with the other release assets.
3. Reads the public keys from `UPDATE_SIGNING_PUBLIC_KEYS` in `AppUpdater.cpp` and checks the
   signature against them. The release fails if the source still has only the placeholder, or if
   the secret doesn't match any embedded public key. So CI never publishes a release that the
   app built from that tag would reject.

Ordinary branch builds don't sign anything and don't need the secret. GitHub doesn't pass
secrets to workflows run for pull requests from forks.

## What the app does

`CAppUpdater::FetchLatest` downloads
`https://github.com/<repo>/releases/latest/download/update.xml` and `.../update.xml.sig`. It
verifies the raw bytes of `update.xml` against each key in `UPDATE_SIGNING_PUBLIC_KEYS` and parses
the file only if one of them verifies. Any failure counts as a failed check: a missing `.sig`
(HTTP 404), a bad signature, or no usable key. The reason is written to the debug log.

Once `update.xml` is trusted, the zip's SHA-256 inside it protects the package, and the existing
URL checks still apply. A replayed older `update.xml` that was correctly signed can't cause a
downgrade, because the app only offers versions newer than its own.

Releases published before this change have no `update.xml.sig`. Builds with signature checking
report a failed check until the first signed release is out. Older builds ignore the `.sig` file
and keep working with signed releases.

## Checking a release by hand

```powershell
openssl dgst -sha256 -sigopt rsa_padding_mode:pss -sigopt rsa_pss_saltlen:32 -verify update-signing-public.pem -signature update.xml.sig update.xml
```

To sign by hand (for example, to re-sign an existing release's `update.xml`), pass
`-sigopt rsa_pss_saltlen:32` explicitly. OpenSSL's default PSS salt length is different, and the
app only accepts a 32-byte salt.

```powershell
openssl dgst -sha256 -sigopt rsa_padding_mode:pss -sigopt rsa_pss_saltlen:32 -sign update-signing.pem -out update.xml.sig update.xml
```

## Rotating the key

`UPDATE_SIGNING_PUBLIC_KEYS` can hold more than one key. Any one of them verifying is enough.

1. Generate a new key pair and add the new public key to the array, keeping the old one.
2. Release a version signed with the **old** key (the secret is unchanged), so existing
   installations accept it and update to a build that trusts both keys.
3. Replace the `UPDATE_SIGNING_KEY` secret with the new private key. Later releases are signed with
   the new key.
4. Once few users are left on old versions, remove the old public key from the array.

## Lost or leaked key

* **Lost:** installed copies only trust the embedded key, so they can't update automatically
  anymore. Users must download a new version by hand from the releases page. Generate a new key
  and publish a release that embeds the new public key.
* **Leaked:** whoever has the key, together with control of the release, could push updates to
  every installation. Rotate right away (steps above, but skip waiting in step 4 and remove the
  leaked key in the very next release). Tell users to update by hand, since a build that still
  trusts the leaked key stays exposed until it updates.
