// USearch - Universal Search
// SPDX-License-Identifier: GPL-2.0-or-later
//
// KeePass-style protection for the saved index.
//   composite key = BLAKE2b(BLAKE2b(password) || BLAKE2b(key file))   (key file optional)
//   master key    = Argon2id(composite key, random salt, 128 MiB, 4 passes)
//   file          = header + 1 MiB chunks, each with a 16-byte tag, in one of two ciphers:
//     XChaCha20-Poly1305 (file version 1), or
//     AES-256 in counter mode + keyed BLAKE2b tag per chunk (file version 2, encrypt-then-MAC;
//       AES from the system: Windows CNG, macOS CommonCrypto, OpenSSL on Linux)
// The header (salt, KDF settings, nonce, size) is authenticated with every chunk,
// and the last chunk is marked, so tampering, truncation and a wrong key are all
// detected. Other primitives: Monocypher 4.0.2 (third_party/monocypher).
#pragma once

#include <QByteArray>
#include <QString>

#include <array>
#include <cstdint>
#include <memory>

namespace us {

struct KdfParams {
    uint32_t memKiB = 128 * 1024;
    uint32_t passes = 4;
    uint32_t lanes = 1;
};

// Key stretching presets: more memory and passes make each password guess cost
// more, and make unlocking take longer. Standard is the default.
enum class KdfStrength { Fast = 0, Standard = 1, Strong = 2 };
KdfParams kdfPreset(KdfStrength s);
// The preset matching these settings, or Standard if none does exactly.
KdfStrength kdfStrengthOf(const KdfParams &k);

// Cipher for the encrypted index. Both use a 256-bit key.
enum class Cipher { XChaCha20 = 0, Aes256 = 1 };

class MasterKey {
public:
    ~MasterKey();
    std::array<uint8_t, 32> key{};
    std::array<uint8_t, 16> salt{};
    KdfParams kdf;
    bool usesKeyFile = false;
};

using MasterKeyPtr = std::shared_ptr<const MasterKey>;

// True if the file starts with the encrypted index header.
bool isEncryptedIndexFile(const QString &path);

// Derives the key for an existing encrypted file (its salt and KDF settings),
// or for a new one (fresh random salt) when path is empty or not encrypted.
// password and keyFileData are wiped by the caller; this function does not keep them.
MasterKeyPtr deriveMasterKey(const QByteArray &passwordUtf8, const QByteArray &keyFileData,
                             const QString &existingFile = QString(), QString *error = nullptr);

// Same key and KDF settings, new salt: used when the password changes.
MasterKeyPtr deriveNewMasterKey(const QByteArray &passwordUtf8, const QByteArray &keyFileData,
                                const KdfParams &kdf = KdfParams());

QByteArray encryptBlob(const QByteArray &plain, const MasterKey &key, Cipher cipher = Cipher::XChaCha20);
// Returns false on a wrong key, a damaged or tampered file.
bool decryptBlob(const QByteArray &file, const MasterKey &key, QByteArray *plain, QString *error);

// Checks the key against an existing encrypted file without returning its contents.
bool verifyMasterKey(const QString &path, const MasterKey &key);

// The cipher an encrypted index file uses (XChaCha20 if it is not one).
Cipher cipherOfFile(const QString &path);

// AES-256 in counter mode (exposed for the tests): XORs the key stream starting at
// counter block firstBlock (iv = initial 128-bit big-endian counter) into data.
bool aes256Ctr(const uint8_t key[32], const uint8_t iv[16], uint64_t firstBlock, uint8_t *data, size_t len);

// 64 random bytes for a new key file.
QByteArray randomKeyFileData();

// Overwrites a file with zeros, then deletes it (best effort: SSD wear levelling
// and file system snapshots can still keep old blocks).
bool shredFile(const QString &path);

// Wipes a buffer holding a secret.
void wipe(QByteArray &secret);

} // namespace us
