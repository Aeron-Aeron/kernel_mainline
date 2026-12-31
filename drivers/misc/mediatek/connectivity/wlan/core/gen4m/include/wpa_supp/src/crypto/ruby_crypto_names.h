/* SPDX-License-Identifier: GPL-2.0 */
/*
 * The kernel crypto library uses the same names with different prototypes.
 * Keep the supplicant copies out of its way.
 */
#ifndef __RUBY_CRYPTO_NAMES_H__
#define __RUBY_CRYPTO_NAMES_H__

#include <crypto/sha1.h>
#include <crypto/sha2.h>

#define hmac_sha1 wpas_hmac_sha1
#define hmac_sha256 wpas_hmac_sha256
#define hmac_sha384 wpas_hmac_sha384
#define sha384_init wpas_sha384_init
#define sha512_init wpas_sha512_init

#endif
