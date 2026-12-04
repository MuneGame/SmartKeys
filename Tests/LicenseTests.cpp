// Pruebas de la licencia (2.1), sin internet: llaves, tokens firmados con Ed25519 y el código de la computadora.
// Los tokens de aquí están firmados con una llave de PRUEBA (no la de MIWN), igual que los firma miwn.net.
//   cmake -DSMARTKEYS_BUILD_TESTS=ON … && cmake --build . --target SmartKeysLicenseTests
#include "License.h"
#include <cstdio>

using namespace smartkeys::license;

namespace
{
    int failures = 0, checks = 0;
    void expect (bool ok, const char* what)
    {
        ++checks;
        if (! ok)
        {
            ++failures;
            std::printf ("FALLA: %s\n", what);
        }
    }

    const uint8_t kTestKey[32] = { 0xea, 0x4a, 0x6c, 0x63, 0xe2, 0x9c, 0x52, 0x0a, 0xbe, 0xf5, 0x50, 0x7b, 0x13, 0x2e, 0xc5, 0xf9,
                                   0x95, 0x47, 0x76, 0xae, 0xbe, 0xbe, 0x7b, 0x92, 0x42, 0x1e, 0xea, 0x69, 0x14, 0x46, 0xd2, 0x2c };

    // { key: SK-ABCD-EFGH-JKLM-NPQR, p: smartkeys, d: DEVICE123, n: "Jean P", max: 2, iat: 1764800000, exp: 1767392000 }
    const char* kValid = "eyJ2IjoxLCJsaWMiOiJsaWNfdGVzdCIsImtleSI6IlNLLUFCQ0QtRUZHSC1KS0xNLU5QUVIiLCJwIjoic21hcnRrZXlzIiwiZCI6IkRFVklDRTEyMyIsIm4iOiJKZWFuIFAiLCJtYXgiOjIsImlhdCI6MTc2NDgwMDAwMCwiZXhwIjoxNzY3MzkyMDAwfQ.nNgkIQjs7g5oMLssx-D9Hbw7-n1wVPWJu9b0Y2pIoZA_wJgcTGb6MF3u7jzNK6lajU3x_5xQ-NyofiJjLCAyBA";
    // El mismo, pero de otro producto
    const char* kOtherProduct = "eyJ2IjoxLCJsaWMiOiJsaWNfdGVzdCIsImtleSI6IlNLLUFCQ0QtRUZHSC1KS0xNLU5QUVIiLCJwIjoib3RyYSIsImQiOiJERVZJQ0UxMjMiLCJuIjoiSmVhbiBQIiwibWF4IjoyLCJpYXQiOjE3NjQ4MDAwMDAsImV4cCI6MTc2NzM5MjAwMH0.JhDcN1tbAkjn9l6p7SZv9xkye5Sfg3d6368iTTJOiUaomdCTy67RywvO--vuao5_HYmR-HSQyCwbaDTtti9qBw";
    // Alguien cambió la computadora ("d") sin poder volver a firmar
    const char* kTampered = "eyJ2IjoxLCJsaWMiOiJsaWNfdGVzdCIsImtleSI6IlNLLUFCQ0QtRUZHSC1KS0xNLU5QUVIiLCJwIjoic21hcnRrZXlzIiwiZCI6Ik9USEVSIiwibiI6IkplYW4gUCIsIm1heCI6MiwiaWF0IjoxNzY0ODAwMDAwLCJleHAiOjE3NjczOTIwMDB9.nNgkIQjs7g5oMLssx-D9Hbw7-n1wVPWJu9b0Y2pIoZA_wJgcTGb6MF3u7jzNK6lajU3x_5xQ-NyofiJjLCAyBA";
}

int main()
{
    // Llaves: se limpian como las escribe la gente
    expect (normalizeKey ("sk-yqwx-8mzy-xsbj-rz7c") == "SK-YQWX-8MZY-XSBJ-RZ7C", "minúsculas");
    expect (normalizeKey ("  SK-YQWX-8MZY-XSBJ-RZ7C\n") == "SK-YQWX-8MZY-XSBJ-RZ7C", "espacios y salto de línea");
    expect (normalizeKey ("SKYQWX8MZYXSBJRZ7C") == "SK-YQWX-8MZY-XSBJ-RZ7C", "sin guiones");
    expect (normalizeKey ("SK--YQWX-8MZY-XSBJ-RZ7C-") == "SK-YQWX-8MZY-XSBJ-RZ7C", "guiones de más");
    expect (looksLikeKey ("SK-YQWX-8MZY-XSBJ-RZ7C"), "llave completa");
    expect (! looksLikeKey ("SK-YQWX-8MZY-XSBJ"), "llave incompleta");
    expect (! looksLikeKey (""), "vacía");

    // Token válido: firmado, de SmartKeys, de esta computadora y al día
    const juce::int64 during = 1765000000, after = 1767392001;
    auto t = checkToken (kValid, "DEVICE123", during, kTestKey);
    expect (t.signatureOk, "firma válida");
    expect (t.matches, "producto y computadora");
    expect (! t.expired, "al día");
    expect (t.isValid(), "token válido");
    expect (t.key == "SK-ABCD-EFGH-JKLM-NPQR", "llave del token");
    expect (t.holder == "Jean P", "nombre");
    expect (t.maxDevices == 2, "máximo de computadoras");
    expect (t.issuedAt == 1764800000 && t.expiresAt == 1767392000, "fechas");

    // Vencido: la firma sigue bien, pero hay que confirmarlo con internet
    t = checkToken (kValid, "DEVICE123", after, kTestKey);
    expect (t.signatureOk && t.matches && t.expired && ! t.isValid(), "vencido");

    // Copiado a otra computadora
    t = checkToken (kValid, "OTRA-COMPUTADORA", during, kTestKey);
    expect (t.signatureOk && ! t.matches && ! t.isValid(), "otra computadora");

    // De otro producto
    t = checkToken (kOtherProduct, "DEVICE123", during, kTestKey);
    expect (t.signatureOk && ! t.matches, "otro producto");

    // Modificado (la firma ya no cuadra)
    t = checkToken (kTampered, "OTHER", during, kTestKey);
    expect (! t.signatureOk && ! t.isValid(), "token modificado");

    // Firmado con otra llave (la de MIWN no lo firmó)
    t = checkToken (kValid, "DEVICE123", during);
    expect (! t.signatureOk, "otra llave pública");

    // Basura
    expect (! checkToken ("", "DEVICE123", during, kTestKey).signatureOk, "vacío");
    expect (! checkToken ("abc.def", "DEVICE123", during, kTestKey).signatureOk, "basura");
    expect (! checkToken (juce::String (kValid).replace (".", ""), "DEVICE123", during, kTestKey).signatureOk, "sin punto");

    // Código de la computadora: siempre el mismo para la misma máquina, 64 caracteres hex, nunca el original
    const auto h1 = hashDeviceId ("MAQUINA-1"), h2 = hashDeviceId ("MAQUINA-1"), h3 = hashDeviceId ("MAQUINA-2");
    expect (h1 == h2 && h1 != h3, "hash estable y distinto");
    expect (h1.length() == 64 && h1.containsOnly ("0123456789abcdef") && ! h1.contains ("MAQUINA"), "hash de 64 hex");
    expect (thisDeviceId().length() == 64, "código de esta computadora");

    std::printf ("Licencia: %d de %d pruebas bien\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}
