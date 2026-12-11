#pragma once

const char SETUP_PAGE[] PROGMEM = R"HTML(<!doctype html>
<html lang="nl"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Beamer instellen</title><style>
body{font:16px system-ui,sans-serif;max-width:32rem;margin:2rem auto;padding:0 1rem;background:#f6f7f8;color:#182028}
main{background:white;padding:1.5rem;border-radius:12px;box-shadow:0 2px 12px #0001}
label{display:block;margin:1rem 0 .35rem}input,select,button{box-sizing:border-box;width:100%;padding:.75rem;font:inherit}
button{margin-top:1.25rem;background:#087d75;color:white;border:0;border-radius:6px;cursor:pointer}
a{color:#087d75}small{color:#52606d}p{line-height:1.5}
</style></head><body><main><h1>Beamer instellen</h1>
<p>Kies je 2,4 GHz-wifinetwerk en vul het wachtwoord in. De ESP32 bewaart dit na een geslaagde verbinding.</p>
<form action="/setup/connect" method="post">
<input type="hidden" name="token" value="%TOKEN%">
<label for="network">Gevonden netwerken</label><select id="network" name="network"><option value="">Kies een netwerk of typ het hieronder</option>%NETWORKS%</select>
<label for="ssid">Netwerknaam handmatig (optioneel)</label><input id="ssid" name="ssid" maxlength="32" autocomplete="off">
<label for="password">Wifi-wachtwoord</label><input id="password" name="password" type="password" maxlength="63" autocomplete="new-password">
%AUTH%
<button type="submit">Verbinden</button></form>
<p><a href="/setup">Netwerken opnieuw zoeken</a></p>
<small>De installatiewifi sluit na een geslaagde installatie. Houd de seriële monitor open voor het nieuwe adres.</small>
</main></body></html>)HTML";
