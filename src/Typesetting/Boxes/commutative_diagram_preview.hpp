#ifndef ATHENA_COMMUTATIVE_DIAGRAM_PREVIEW_HPP
#define ATHENA_COMMUTATIVE_DIAGRAM_PREVIEW_HPP

#include "Typesetting/boxes.hpp"
#include <functional>

// Evaluated by the owning editor during screen painting, not by export.
void set_commutative_diagram_preview (box diagram, std::function<box()> preview);

#endif
