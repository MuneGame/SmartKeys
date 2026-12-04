#include "License.h"

extern "C"
{
   #include "ThirdParty/monocypher/monocypher-ed25519.h"
}

namespace smartkeys::license
{
// https://miwn.net/api/license/public-key  →  publicKeyHex
// d1fb6b01292b5a33a8c6574df209136701f7a45af07923a82f13e1f9591f9a44
const uint8_t kMiwnPublicKey[32] = {
    0xd1, 0xfb, 0x6b, 0x01, 0x29, 0x2b, 0x5a, 0x33, 0xa8, 0xc6, 0x57, 0x4d, 0xf2, 0x09, 0x13, 0x67,
    0x01, 0xf7, 0xa4, 0x5a, 0xf0, 0x79, 0x23, 0xa8, 0x2f, 0x13, 0xe1, 0xf9, 0x59, 0x1f, 0x9a, 0x44
};

//==============================================================================
juce::String normalizeKey (const juce::String& raw)
{
    juce::String out;
    for (auto c : raw.toUpperCase())
    {
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
            out << juce::String::charToString (c);
        else if (c == '-' && out.isNotEmpty() && ! out.endsWithChar ('-'))
            out << "-";
    }
    out = out.trimCharactersAtEnd ("-");

    // Sin guiones (pegada como un solo bloque): se vuelven a poner (prefijo + 4 grupos de 4)
    if (! out.containsChar ('-') && out.length() > 16)
    {
        const auto prefix = out.dropLastCharacters (16);
        const auto body = out.getLastCharacters (16);
        out = prefix + "-" + body.substring (0, 4) + "-" + body.substring (4, 8) + "-"
                         + body.substring (8, 12) + "-" + body.substring (12, 16);
    }
    return out.substring (0, 40);
}

bool looksLikeKey (const juce::String& key)
{
    juce::StringArray parts;
    parts.addTokens (key, "-", {});
    if (parts.size() != 5 || parts[0].isEmpty() || parts[0].length() > 6)
        return false;
    for (int i = 1; i < 5; ++i)
        if (parts[i].length() != 4)
            return false;
    return true;
}

juce::MemoryBlock fromBase64Url (const juce::String& s)
{
    auto b64 = s.replaceCharacter ('-', '+').replaceCharacter ('_', '/');
    while (b64.length() % 4 != 0)
        b64 << "=";
    juce::MemoryOutputStream out;
    if (! juce::Base64::convertFromBase64 (out, b64))
        return {};
    return out.getMemoryBlock();
}

TokenInfo checkToken (const juce::String& token, const juce::String& deviceId,
                      juce::int64 nowSeconds, const uint8_t* publicKey)
{
   #ifdef SMARTKEYS_LICENSE_TEST_HOOKS   // prueba local: la llave pública de la copia de miwn.net
    static uint8_t testKey[32];
    if (publicKey == kMiwnPublicKey)
        if (auto hex = juce::SystemStats::getEnvironmentVariable ("SMARTKEYS_LICENSE_PUBKEY", {}); hex.length() == 64)
        {
            for (int i = 0; i < 32; ++i)
                testKey[i] = (uint8_t) hex.substring (i * 2, i * 2 + 2).getHexValue32();
            publicKey = testKey;
        }
   #endif
    TokenInfo r;
    const int dot = token.indexOfChar ('.');
    if (dot <= 0 || publicKey == nullptr)
        return r;

    const auto body = token.substring (0, dot);   // se firma el texto base64url tal cual
    const auto sig = fromBase64Url (token.substring (dot + 1));
    if (sig.getSize() != 64)
        return r;

    const auto bodyUtf8 = body.toStdString();
    r.signatureOk = crypto_ed25519_check (static_cast<const uint8_t*> (sig.getData()), publicKey,
                                          reinterpret_cast<const uint8_t*> (bodyUtf8.data()), bodyUtf8.size()) == 0;
    if (! r.signatureOk)
        return r;

    const auto json = juce::JSON::parse (fromBase64Url (body).toString());
    if (! json.isObject())
    {
        r.signatureOk = false;
        return r;
    }

    r.key = json["key"].toString();
    r.holder = json["n"].isString() ? json["n"].toString() : juce::String();
    r.issuedAt = (juce::int64) json["iat"];
    r.expiresAt = (juce::int64) json["exp"];
    r.maxDevices = (int) json["max"];
    r.matches = json["p"].toString() == kProductId && deviceId.isNotEmpty() && json["d"].toString() == deviceId;
    r.expired = r.expiresAt <= nowSeconds;
    return r;
}

juce::String hashDeviceId (const juce::String& rawMachineId)
{
    const auto text = ("miwn-smartkeys|" + rawMachineId).toStdString();
    uint8_t hash[64];
    crypto_sha512 (hash, reinterpret_cast<const uint8_t*> (text.data()), text.size());
    return juce::String::toHexString (hash, 32, 0);   // 64 caracteres
}

juce::String thisDeviceId()
{
    auto id = juce::SystemStats::getUniqueDeviceID();
    if (id.isEmpty())
    {
        // Muy raro: si el sistema no da un identificador, se crea uno al azar y se guarda
        // (sigue siendo de esta computadora porque vive en la carpeta del usuario)
        auto f = LicenseManager::getLicenseFile().getSiblingFile ("device.txt");
        id = f.loadFileAsString().trim();
        if (id.isEmpty())
        {
            id = juce::Uuid().toString();
            f.getParentDirectory().createDirectory();
            f.replaceWithText (id);
        }
    }
    return hashDeviceId (id);
}

//==============================================================================
static juce::int64 nowSeconds() { return juce::Time::currentTimeMillis() / 1000; }

juce::File LicenseManager::getLicenseFile()
{
    return juce::File::getSpecialLocation (juce::File::userApplicationDataDirectory)
            .getChildFile ("MIWN").getChildFile ("SmartKeys").getChildFile ("license.json");
}

LicenseManager::LicenseManager()
{
   #if SMARTKEYS_LICENSE_CHECK
    deviceId = thisDeviceId();
    load();
    startTimer (60 * 60 * 1000);   // cada hora mira si toca confirmar (con internet, cada semana)
   #else
    state = State::licensed;
    licensed = true;
   #endif
}

LicenseManager::~LicenseManager()
{
    stopTimer();
    pool.removeAllJobs (true, 20000);
}

void LicenseManager::load()
{
    const auto json = juce::JSON::parse (getLicenseFile());
    key = normalizeKey (json["key"].toString());
    token = json["token"].toString();
    info = checkToken (token, deviceId, nowSeconds());

    if (info.isValid() && info.key == key)
    {
        setState (State::licensed);
        if (nowSeconds() - info.issuedAt > kRefreshAfterSeconds)
            run ("validate", key, false);
    }
    else if (key.isNotEmpty() && info.signatureOk && info.matches && info.key == key)
    {
        setState (State::needsInternet);   // estaba activada aquí; sólo hay que confirmarla
        run ("validate", key, false);
    }
    else if (key.isNotEmpty())
    {
        setState (State::checking);        // hay llave pero no token de esta computadora: activar
        run ("activate", key, false);
    }
    else
    {
        setState (State::needsKey);
    }
}

void LicenseManager::save()
{
    auto f = getLicenseFile();
    f.getParentDirectory().createDirectory();
    auto* obj = new juce::DynamicObject();
    obj->setProperty ("key", key);
    obj->setProperty ("token", token);
    obj->setProperty ("savedAt", juce::Time::getCurrentTime().toISO8601 (true));
    f.replaceWithText (juce::JSON::toString (juce::var (obj)));
}

void LicenseManager::applyToken (const juce::String& newToken)
{
    token = newToken;
    info = checkToken (token, deviceId, nowSeconds());
}

void LicenseManager::setState (State s, const juce::String& msg)
{
    state = s;
    if (msg.isNotEmpty() || s == State::licensed)
        message = msg;
    licensed.store (s == State::licensed, std::memory_order_relaxed);
    ++changes;
}

void LicenseManager::timerCallback()
{
    if (busy || key.isEmpty())
        return;
    if (state == State::licensed && nowSeconds() - info.issuedAt > kRefreshAfterSeconds)
        run ("validate", key, false);
    else if (state == State::needsInternet)
        run ("validate", key, false);
}

void LicenseManager::activate (const juce::String& rawKey)
{
    const auto k = normalizeKey (rawKey);
    if (! looksLikeKey (k))
    {
        setState (state == State::licensed ? state : State::needsKey,
                  juce::String::fromUTF8 ("Esa llave no se ve completa. Cópiala de miwn.net (se ve así: SK-XXXX-XXXX-XXXX-XXXX)."));
        return;
    }
    run ("activate", k, true);
}

void LicenseManager::deactivate()
{
    if (key.isNotEmpty())
        run ("deactivate", key, true);
}

void LicenseManager::refresh()
{
    if (key.isNotEmpty())
        run ("validate", key, true);
}

LicenseManager::Reply LicenseManager::post (const juce::String& action, const juce::var& body)
{
    Reply reply;
    int status = 0;
    juce::String base (kApiBase);
   #ifdef SMARTKEYS_LICENSE_TEST_HOOKS   // sólo en la prueba local contra una copia de miwn.net (nunca en el plugin)
    if (auto env = juce::SystemStats::getEnvironmentVariable ("SMARTKEYS_LICENSE_API", {}); env.isNotEmpty())
        base = env;
   #endif
    const auto url = juce::URL (base + action).withPOSTData (juce::JSON::toString (body, true));
    auto options = juce::URL::InputStreamOptions (juce::URL::ParameterHandling::inPostData)
                       .withExtraHeaders ("Content-Type: application/json\r\nAccept: application/json")
                       .withConnectionTimeoutMs (12000)
                       .withNumRedirectsToFollow (2)
                       .withStatusCode (&status);
    if (auto stream = url.createInputStream (options))
    {
        reply.json = juce::JSON::parse (stream->readEntireStreamAsString());
        reply.status = status != 0 ? status : 200;
    }
    return reply;
}

void LicenseManager::run (const juce::String& action, const juce::String& keyToUse, bool userAction)
{
    if (busy)
        return;
    busy = true;
    if (userAction)
        message = {};
    ++changes;

    auto* body = new juce::DynamicObject();
    body->setProperty ("key", keyToUse);
    body->setProperty ("deviceId", deviceId);
    body->setProperty ("deviceName", juce::SystemStats::getComputerName().substring (0, 80));
    body->setProperty ("platform", juce::SystemStats::getOperatingSystemName().substring (0, 40));
    body->setProperty ("product", kProductId);
    const juce::var payload (body);

    juce::WeakReference<LicenseManager> weak (this);
    pool.addJob ([weak, action, keyToUse, userAction, payload]
    {
        const auto reply = post (action, payload);
        juce::MessageManager::callAsync ([weak, action, keyToUse, userAction, reply]
        {
            if (auto* self = weak.get())
                self->finish (action, keyToUse, userAction, reply);
        });
    });
}

void LicenseManager::finish (const juce::String& action, const juce::String& keyUsed, bool userAction, const Reply& reply)
{
    busy = false;
    const auto serverMessage = reply.json["message"].toString();
    const auto reason = reply.json["reason"].toString();
    const bool ok = (bool) reply.json["ok"];

    if (reply.status == 0)
    {
        // Sin conexión: si la licencia guardada sigue al día, todo sigue igual
        const auto noNet = juce::String::fromUTF8 ("No se pudo conectar con miwn.net. Revisa tu internet e intenta otra vez.");
        if (action == "deactivate")
            setState (state, noNet);
        else if (info.isValid() && info.key == key)
            setState (State::licensed, userAction ? noNet : juce::String());
        else if (action == "activate" && ! userAction)
            setState (State::needsKey, noNet);
        else
            setState (state == State::checking ? State::needsKey : state, noNet);
        return;
    }

    if (action == "deactivate")
    {
        if (ok || reason == "invalid" || reason == "revoked")
        {
            key = {};
            token = {};
            info = {};
            save();
            setState (State::needsKey, juce::String::fromUTF8 ("Listo: esta computadora quedó libre. Puedes usar tu llave en otra."));
        }
        else
        {
            setState (state, serverMessage.isNotEmpty() ? serverMessage : juce::String::fromUTF8 ("No se pudo liberar ahora. Intenta otra vez."));
        }
        return;
    }

    if (ok)
    {
        const auto newToken = reply.json["token"].toString();
        const auto checked = checkToken (newToken, deviceId, nowSeconds());
        if (checked.isValid())
        {
            key = keyUsed;
            token = newToken;
            info = checked;
            save();
            setState (State::licensed, action == "activate" && userAction
                                           ? juce::String::fromUTF8 ("¡Listo! SmartKeys quedó activado en esta computadora.")
                                           : juce::String());
        }
        else
        {
            setState (info.isValid() ? State::licensed : State::needsKey,
                      juce::String::fromUTF8 ("La respuesta de miwn.net no se pudo comprobar. Intenta otra vez o escríbenos a info@miwn.net."));
        }
        return;
    }

    // miwn.net dijo que no
    if (reply.status == 429)
    {
        setState (info.isValid() ? State::licensed : (state == State::checking ? State::needsKey : state),
                  serverMessage.isNotEmpty() ? serverMessage : juce::String::fromUTF8 ("Demasiados intentos. Espera un rato."));
        return;
    }
    if (action == "validate" || (action == "activate" && ! userAction))
    {
        // La llave ya no sirve en esta computadora (la liberaron desde miwn.net, la desactivaron, etc.)
        token = {};
        info = {};
        save();
    }
    setState (state == State::licensed && action == "activate" && userAction ? State::licensed : State::needsKey,
              serverMessage.isNotEmpty() ? serverMessage : juce::String::fromUTF8 ("No se pudo activar. Revisa la llave."));
}
}
