-- GrayDR Engine Lab smoke test.
-- Sends one harmless command through the engine queue, then waits for the
-- parser to deliver the resulting prompt.
dr.send("look")
dr.wait_prompt()
