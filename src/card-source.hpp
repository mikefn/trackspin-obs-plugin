#pragma once

namespace trackspin {
// Регистрирует тип источника OBS «Сейчас играет» (trackspin_card).
void register_card_source();
// Stops the background status check (module unload).
void stop_card_source();
} // namespace trackspin
