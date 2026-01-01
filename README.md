# RDAC to WAV Decoding

A collection of C and Go code to decode Roland's old RDAC audio encoding format used in their VS line of recorders. 

This is an initial upload of the code I have found on my old systems. I developed it on and off over the last 16 years. It could probably use a bit more organization :)

All the important bits for decoding RDAC and unscrambling the custom FAT file format are here.

Enjoy!

Randy

## J8R to WAV

./rdac2wav -m MT2 -r 88200 -d 16 -c 1024K -s 56 PHRASE0020.J8R out.wav

