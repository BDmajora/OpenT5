#pragma once

#include "bdCypher.h"

#include <libs/libtomcrypt-1.17/src/headers/tomcrypt.h>

// Triple DES cypher in CBC mode built on libtomcrypt.
struct bdCypher3Des : bdCypher
{
    // Cipher chain state with a negative cipher index until init succeeds.
    symmetric_CBC m_cbc;

    // Creates a cypher without a key.
    bdCypher3Des();
    // Destroys the cypher.
    virtual ~bdCypher3Des() = default;

    // Starts the cipher chain with a key.
    bool init(const unsigned char *buf, unsigned int size);
    // Encrypts a buffer with an IV.
    virtual bool encrypt(const unsigned __int8 *, const unsigned __int8 *, unsigned __int8 *, const unsigned int) override;
    // Decrypts a buffer with an IV.
    virtual bool decrypt(const unsigned __int8 *, const unsigned __int8 *, unsigned __int8 *, const unsigned int) override;
};
