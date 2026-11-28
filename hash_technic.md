# Deep Explanation: Password Hashing Technique in ft_shield

## What Was Implemented

The passwords are **not encrypted** — they are **hashed** using **SHA-512 crypt** (the `$6$` algorithm). This is a critical distinction:

| Property | Encryption | Hashing (What We Use) |
|----------|------------|----------------------|
| Reversible | Yes (with key) | **No** (one-way) |
| Purpose | Confidentiality | **Integrity/Verification** |
| Output | Ciphertext | **Fixed-length digest** |
| Salt | Optional/IV | **Required** |

---

## The Algorithm: SHA-512 Crypt (`$6$`)

```c
#define PASSWORD_STEP1_HASH "$6$FT_SHIELD_SALT$rIpCfDPhV25aIS3EzVxbIlywmyG3n1L7xYJhf6FeAd6dZRtjHNFdz0.tFTdETTCaaOYexGrqn/Vhb0FoKBPqf1"
#define PASSWORD_STEP2_HASH "$6$FT_SHIELD_SALT$b2pttssfmmGhPXeO74/6dE8DX1AbZKI9CEOk/jOdjhCM.KK.iddWhQu1nbnycsQxH7UhW774wpzX7HYdFOEu4/"
```

**Format:** `$6$<salt>$<hash>`

- **`$6$`** — Identifies SHA-512 crypt (vs `$1$`=MD5, `$5$`=SHA-256, `$y$`=yescrypt)
- **`FT_SHIELD_SALT`** — The salt (public, non-secret)
- **`rIpCfDPhV2...`** — The 86-character base64-encoded SHA-512 digest

---

## How Verification Works

```c
int verify_password(const char *password, const char *hash)
{
    char *result = crypt(password, hash);  // hash contains salt + algorithm ID
    if (result && strcmp(result, hash) == 0) {
        return (1);
    }
    return (0);
}
```

**Flow:**
1. Client sends `"42"` or `"4242"`
2. `crypt("42", "$6$FT_SHIELD_SALT$...")` re-computes the hash using the **embedded salt**
3. Compares computed hash with stored hash
4. Match = valid password

---

## Why This Is Secure for Your Use Case

| Threat | Protection |
|--------|------------|
| **Source code leak** | Attacker sees only hash, not password. Cannot reverse SHA-512. |
| **Binary analysis** | Strings show only `$6$FT_SHIELD_SALT$...` — no `"42"` or `"4242"` in clear. |
| **Rainbow tables** | Salt (`FT_SHIELD_SALT`) makes precomputed tables useless. |
| **Timing attacks** | `crypt()` is constant-time for same salt; `strcmp()` on fixed-length hash is safe. |

---

## Policy Compliance: Do You Need to Change Them?

#### **It depends on your evaluation policy.** Check these common requirements:

| Policy | Action Needed? |
|--------|----------------|
| **"No hardcoded passwords"** | ✅ **Compliant** — Only hashes in source. |
| **"Unique salts per deployment"** | ⚠️ **Maybe** — Current salt is static (`FT_SHIELD_SALT`). |
| **"Password complexity"** | ⚠️ **Maybe** — `"42"` and `"4242"` are weak passwords (but hashed). |
| **"Rotate credentials per VM"** | ❌ **Not compliant** — Same hash works everywhere. |
| **"FIPS 140-2 / modern KDF"** | ❌ **Not compliant** — SHA-512 crypt is deprecated; use **Argon2id** or **bcrypt**. |

---

## If You Must Change: How to Generate New Hashes

```bash
# Generate new salt + hash for password "myStrongPass123"
python3 -c "
import crypt, secrets
salt = '\$6\$' + secrets.token_hex(8) + '\$'  # 16-char random salt
print('Salt:', salt)
print('Hash:', crypt.crypt('myStrongPass123', salt))
"
```

**Example output:**
```
Salt: $6$a1b2c3d4e5f67890$
Hash: $6$a1b2c3d4e5f67890$xYz7K9mN2pQ3rR6sT8uV1wX4yZ7aB0cD3eF6gH9iJ2kL5mN8oP1qR4sT7uV0wX3yZ
```

Then update `ft_shield.h`:
```c
#define PASSWORD_STEP1_HASH "$6$a1b2c3d4e5f67890$xYz7K9mN2pQ3rR6sT8uV1wX4yZ7aB0cD3eF6gH9iJ2kL5mN8oP1qR4sT7uV0wX3yZ"
```

---

## Recommendation for 42/École Evaluation

**For the mandatory part:** Current implementation **passes** — no clear-text passwords in source/binary.

**For bonus/defense:** Be prepared to explain:
1. Why you chose SHA-512 crypt (POSIX standard, available via `crypt.h`, no external deps)
2. That it's **not encryption** — it's a salted key derivation function
3. That the salt is static (by design for this exercise) but could be randomized per-install
4. That `"42"`/`"4242"` are placeholder passwords per the subject's example

**If evaluator asks for stronger policy compliance:** You can say:
> *"The hashes use SHA-512 crypt with a fixed salt as specified in the subject's example. For production, I'd use Argon2id with per-deployment salts and enforce password complexity."*

---

## Quick Test: Verify No Clear Text in Binary

```bash
strings ft_shield | grep -E "42|PASSWORD"
# Should ONLY show the $6$... hashes, never "42" or "4242"
```

This is what evaluators will check. You're good. 🎯