#pragma once

// Licencia de SmartKeys (2.1): la llave gratis que viene con la cuenta de miwn.net.
//
// - La persona pega su llave (miwn.net → Descargas, con su cuenta). SmartKeys la activa en
//   https://miwn.net/api/license/activate con un código de esta computadora (un hash del
//   identificador del equipo; nunca el original). Cada llave sirve en 2 computadoras.
// - miwn.net devuelve un "token" firmado con Ed25519 (llave + producto + esta computadora + vence
//   en 30 días). SmartKeys lo guarda y lo verifica SIN internet con la llave pública de MIWN, así
//   que funciona en el estudio sin conexión. Si copian el archivo a otra computadora, el código
//   no coincide y pide activar.
// - Con internet, cada semana confirma la licencia en segundo plano y recibe un token nuevo. Si
//   pasan 30 días sin internet, pide conectarse una vez.
// - Sin licencia, SmartKeys no suena ni manda MIDI (sale la pantalla «Activa SmartKeys»).
//
// Un solo administrador por proceso (juce::SharedResourcePointer): todas las instancias del
// plugin abiertas en el DAW comparten la misma licencia. El hilo de audio sólo lee un atómico.

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <atomic>
#include <cstdint>

#ifndef SMARTKEYS_LICENSE_CHECK
 #define SMARTKEYS_LICENSE_CHECK 1
#endif

namespace smartkeys::license
{
    // Llave pública de MIWN (https://miwn.net/api/license/public-key). No es secreta.
    extern const uint8_t kMiwnPublicKey[32];
    inline constexpr const char* kProductId = "smartkeys";
    inline constexpr const char* kApiBase = "https://miwn.net/api/license/";
    inline constexpr const char* kGetKeyUrl = "https://miwn.net/#descargas";
    inline constexpr const char* kAccountUrl = "https://miwn.net/account.html#llaves";
    inline constexpr juce::int64 kRefreshAfterSeconds = 7 * 24 * 3600;   // confirmar cada semana

    // ---- Funciones puras (se prueban sin internet: Tests/LicenseTests.cpp) ----

    // "sk-yqwx 8mzy…" -> "SK-YQWX-8MZY-XSBJ-RZ7C" (mayúsculas, sólo letras, números y guiones)
    juce::String normalizeKey (const juce::String& raw);
    bool looksLikeKey (const juce::String& key);

    // base64url (sin relleno) -> bytes
    juce::MemoryBlock fromBase64Url (const juce::String& s);

    struct TokenInfo
    {
        bool signatureOk = false;   // firmado por MIWN
        bool matches = false;       // es de SmartKeys y de esta computadora
        bool expired = true;
        juce::String key, holder;
        juce::int64 issuedAt = 0, expiresAt = 0;
        int maxDevices = 0;

        bool isValid() const noexcept { return signatureOk && matches && ! expired; }
    };

    // Verifica el token (firma Ed25519, producto, computadora y fecha). 'publicKey' de 32 bytes.
    TokenInfo checkToken (const juce::String& token, const juce::String& deviceId,
                          juce::int64 nowSeconds, const uint8_t* publicKey = kMiwnPublicKey);

    // Código de esta computadora (hash SHA-512 del identificador del equipo, en hexadecimal)
    juce::String hashDeviceId (const juce::String& rawMachineId);
    juce::String thisDeviceId();

    //==========================================================================
    class LicenseManager : private juce::Timer
    {
    public:
        enum class State
        {
            checking,       // leyendo el archivo / confirmando (al abrir)
            licensed,       // todo bien
            needsKey,       // no hay llave, o la llave ya no sirve en esta computadora
            needsInternet,  // la licencia está bien pero pasaron 30 días sin confirmarla
        };

        LicenseManager();
        ~LicenseManager() override;

        // Hilo de audio: ¿puede sonar? (sin bloqueos)
        bool isLicensed() const noexcept
        {
           #if SMARTKEYS_LICENSE_CHECK
            return licensed.load (std::memory_order_relaxed);
           #else
            return true;
           #endif
        }

        // Hilo de mensajes
        State getState() const noexcept { return state; }
        bool isBusy() const noexcept { return busy; }
        juce::String getKey() const { return key; }
        juce::String getHolder() const { return info.holder; }
        int getMaxDevices() const noexcept { return info.maxDevices; }
        juce::int64 getExpiresAt() const noexcept { return info.expiresAt; }
        juce::String getMessage() const { return message; }   // el último aviso (error o éxito)
        uint32_t getChangeCount() const noexcept { return changes.load(); }

        void activate (const juce::String& rawKey);   // en segundo plano
        void deactivate();                            // libera esta computadora
        void refresh();                               // confirmar ahora (REINTENTAR)

        // Dónde se guarda: ~/Library/Application Support/MIWN/SmartKeys (Mac) o %APPDATA%\MIWN\SmartKeys
        static juce::File getLicenseFile();

    private:
        struct Reply
        {
            int status = 0;            // 0: no hubo conexión
            juce::var json;
        };
        static Reply post (const juce::String& action, const juce::var& body);

        void timerCallback() override;
        void load();
        void save();
        void applyToken (const juce::String& newToken);
        void setState (State s, const juce::String& msg = {});
        void run (const juce::String& action, const juce::String& keyToUse, bool userAction);
        void finish (const juce::String& action, const juce::String& keyUsed, bool userAction, const Reply& reply);

        juce::String deviceId, key, token, message;
        TokenInfo info;
        State state = State::checking;
        bool busy = false;
        std::atomic<bool> licensed { false };
        std::atomic<uint32_t> changes { 0 };
        juce::ThreadPool pool { juce::ThreadPoolOptions{}.withThreadName ("SmartKeys License").withNumberOfThreads (1) };

        JUCE_DECLARE_WEAK_REFERENCEABLE (LicenseManager)
        JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LicenseManager)
    };
}
