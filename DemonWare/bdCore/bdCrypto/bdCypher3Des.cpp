#include "bdCypher3Des.h"

#include <cstring>

#include <DemonWare/bdPlatform/bdPlatformLog/bdPlatformLog.h>

// Source path reported by every log message of this file.
static const char bdCypher3DesFile[] = "C:\\projects_pc\\cod\\codsrc\\DemonWare\\bdCore\\bdCrypto\\bdCypher3Des.cpp";

// Logs message and the text of the libtomcrypt error code under the name of function.
static void bdCypher3DesLogError(const char *function, unsigned int line, const char *message, int error)
{
    bdLogMessage(BD_LOG_ERROR, "err/", "cypher3DES", bdCypher3DesFile, function, line, "%s", message);
    if (error)
        bdLogMessage(BD_LOG_ERROR, "err/", "cypher3DES", bdCypher3DesFile, function, line, "> %s", error_to_string(error));
}

// Creates a cypher without a key and registers the triple DES cipher when the library provides it.
bdCypher3Des::bdCypher3Des()
{
    std::memset(&m_cbc, 0, sizeof(m_cbc));
    m_cbc.cipher = -1;
#ifdef LTC_DES
    if (register_cipher(&des3_desc) == -1)
        bdCypher3DesLogError("bdCypher3Des::bdCypher3Des", 0x17u, "Error registering cipher.", 0);
#endif
}

// Starts the cipher chain with the key in buf and a zero IV of one block and returns whether it succeeded.
bool bdCypher3Des::init(const unsigned char *buf, unsigned int size)
{
    unsigned char iv[MAXBLOCKSIZE] = {};
    const int cipher = find_cipher("3des");
    const int error = buf && cipher >= 0 ? cbc_start(cipher, iv, buf, static_cast<int>(size), 0, &m_cbc) : CRYPT_INVALID_CIPHER;
    if (error == CRYPT_OK)
        return true;
    m_cbc.cipher = -1;
    bdCypher3DesLogError("bdCypher3Des::init", 0x2Du, "Error starting cipher.", 0);
    return false;
}

// Encrypts size bytes of src into dst with the eight byte IV in iv and returns whether it succeeded.
bool bdCypher3Des::encrypt(const unsigned __int8 *iv, const unsigned __int8 *src, unsigned __int8 *dst, unsigned int size)
{
    if (m_cbc.cipher < 0 || !iv || ((!src || !dst) && size))
    {
        bdCypher3DesLogError("bdCypher3Des::encrypt", 0x3Cu, "Cypher not ready.", 0);
        return false;
    }
    int error = cbc_setiv(iv, 8u, &m_cbc);
    if (error)
    {
        bdCypher3DesLogError("bdCypher3Des::encrypt", 0x3Cu, "Failed to set IV seed", error);
        return false;
    }
    if (!size)
        return true;
    error = cbc_encrypt(src, dst, size, &m_cbc);
    if (error)
    {
        bdCypher3DesLogError("bdCypher3Des::encrypt", 0x4Bu, "Error encrypting ", error);
        return false;
    }
    return true;
}

// Decrypts size bytes of src into dst with the eight byte IV in iv and returns whether it succeeded.
bool bdCypher3Des::decrypt(const unsigned __int8 *iv, const unsigned __int8 *src, unsigned __int8 *dst, unsigned int size)
{
    if (m_cbc.cipher < 0 || !iv || ((!src || !dst) && size))
    {
        bdCypher3DesLogError("bdCypher3Des::decrypt", 0x5Du, "Cypher not ready.", 0);
        return false;
    }
    int error = cbc_setiv(iv, 8u, &m_cbc);
    if (error)
    {
        bdCypher3DesLogError("bdCypher3Des::decrypt", 0x5Du, "Failed to set IV seed", error);
        return false;
    }
    if (!size)
        return true;
    error = cbc_decrypt(src, dst, size, &m_cbc);
    if (error)
    {
        bdCypher3DesLogError("bdCypher3Des::decrypt", 0x6Au, "Error decrypting.", error);
        return false;
    }
    return true;
}
