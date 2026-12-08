#pragma once

// Interface of symmetric cyphers that work on whole blocks with an IV.
struct bdCypher
{
    // Destroys the cypher.
    virtual ~bdCypher() = default;
    // Encrypts a buffer with an IV.
    virtual bool encrypt(const unsigned __int8 *, const unsigned __int8 *, unsigned __int8 *, const unsigned int) = 0;
    // Decrypts a buffer with an IV.
    virtual bool decrypt(const unsigned __int8 *, const unsigned __int8 *, unsigned __int8 *, const unsigned int) = 0;
};
