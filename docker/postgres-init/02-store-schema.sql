\connect store_db

CREATE TABLE IF NOT EXISTS submissions (
    id                BIGSERIAL PRIMARY KEY,
    student           TEXT        NOT NULL,
    assignment_id     TEXT        NOT NULL,
    original_filename TEXT        NOT NULL,
    size_bytes        BIGINT      NOT NULL CHECK (size_bytes > 0),
    content_sha256    TEXT        NOT NULL DEFAULT '',
    version           INTEGER     NOT NULL DEFAULT 1,
    submitted_at      TIMESTAMPTZ NOT NULL DEFAULT now(),
    UNIQUE (student, assignment_id)
);
