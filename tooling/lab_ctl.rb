# lab_ctl.rb — drive the VISIBLE GrayDR test rig over LabLink
# (GRAYDR_LAB_PORT, default 17895; set by Launch Engine Lab.cmd).
#
#   ruby lab_ctl.rb list
#   ruby lab_ctl.rb launch <Character>
#   ruby lab_ctl.rb command <Character> "<text>"   (e.g. ".buffs")
#   ruby lab_ctl.rb close <Character>
#
# Output/verdicts come from the always-on session transcripts:
#   graydr-engine-lab-package\engine-lab-<ver>\logs\sessions\

require 'json'
require 'socket'

PORT = (ENV['GRAYDR_LAB_PORT'] || 17895).to_i

op = ARGV[0]
abort 'usage: lab_ctl.rb list|launch|command|close [character] [text]' if op.nil?

request = { 'op' => op }
request['character'] = ARGV[1] if ARGV[1]
request['text'] = ARGV[2] if ARGV[2]

begin
  socket = TCPSocket.new('127.0.0.1', PORT)
rescue StandardError => error
  abort "no LabLink on port #{PORT} (is the lab GrayDR running?): #{error}"
end
socket.write(JSON.generate(request) + "\n")
line = socket.gets
socket.close
abort 'no reply' if line.nil?
puts line
response = JSON.parse(line)
exit(response['ok'] ? 0 : 1)
