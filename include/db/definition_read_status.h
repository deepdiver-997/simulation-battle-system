#ifndef SBS_DEFINITION_READ_STATUS_H
#define SBS_DEFINITION_READ_STATUS_H

namespace official_data {

// A factory cache miss can span several optional queries. Preserve their
// ordinary fallbacks, but distinguish a failed SQLite read from an absent row.
class DefinitionReadStatus {
public:
    DefinitionReadStatus() noexcept;
    ~DefinitionReadStatus();
    DefinitionReadStatus(const DefinitionReadStatus&) = delete;
    DefinitionReadStatus& operator=(const DefinitionReadStatus&) = delete;

    bool complete() const noexcept { return complete_; }

private:
    bool complete_ = true;
    bool* previous_;
};

}  // namespace official_data

#endif
