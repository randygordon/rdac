#include <stdio.h>
#include <sys/stat.h>
#include <string.h>
#include <stdlib.h>

#include "decode.h"
#include "wav.h"

/*
    VS to WAV file converter for Roland VS. Version 0.99

    Copyright 2006 LGPL by Randy Gordon (randy@integrand.com)

    Special thanks to Danielo for solving many of the MTP patterns.
*/

//*****************************************************************************
// Mode table
//
// Every RDAC mode is read the same way: fixed-size blocks in, 16 sample
// frames out per block. What differs between modes is captured in this
// table, so a single conversion loop (convert() below) handles them all.
//*****************************************************************************

// Uniform decoder signature. 'state' carries the previous block's last sample
// for the predictive RDAC modes; the linear modes ignore it.
typedef void (*blockDecoder)(int *state, unsigned char *in, int *out);

typedef struct {
    const char  *name;          // value accepted by -m
    blockDecoder decode;
    int          blockBytes;    // bytes read per block
    int          nativeBits;    // bit depth the decoder produces (16 or 24)
    int          channels;      // 1, or 2 for CDR
    int          blocksPer32k;  // >0 if blocks are packed into 32K clusters...
    int          blocksPer64k;  // ...or 64K clusters, with padding at the end
} modeInfo;

static void decMTP(int *s, unsigned char *in, int *out) { decodeMTP(*s, in, out); *s = out[15]; }
static void decMT1(int *s, unsigned char *in, int *out) { decodeMT1(*s, in, out); *s = out[15]; }
static void decMT2(int *s, unsigned char *in, int *out) { decodeMT2(*s, in, out); *s = out[15]; }
static void decM16(int *s, unsigned char *in, int *out) { (void)s; decodeM16(in, out); }
static void decM24(int *s, unsigned char *in, int *out) { (void)s; decodeM24(in, out); }
static void decCDR(int *s, unsigned char *in, int *out) { (void)s; decodeCDR(in, out); }

static void decVSR(int *s, unsigned char *in, int *out)
{
    // VSR mode is like MTP, but seems to need this bit of post-processing.
    // The predictor state is taken *before* the post-processing.
    int j;
    decodeMTP(*s, in, out);
    *s = out[15];
    for (j = 0; j < 16; j++) {
        if      (out[j] >=  65536) out[j] -= 65536;
        else if (out[j] <= -65536) out[j] += 65536;
        else                       out[j] = 0;
    }
}

static const modeInfo MODES[] = {
    // name   decoder  bytes  bits  ch   /32K   /64K
    { "mtp",  decMTP,     16,   24,  1,     0,     0 },
    { "vsr",  decVSR,     16,   24,  1,     0,     0 },
    { "mt1",  decMT1,     16,   16,  1,     0,     0 },
    { "mt2",  decMT2,     12,   16,  1,  2730,  5460 },
    { "m16",  decM16,     32,   16,  1,     0,     0 },
    { "m24",  decM24,     48,   24,  1,   682,  1364 },
    { "cdr",  decCDR,     64,   16,  2,     0,     0 },
};
#define NUM_MODES ((int)(sizeof(MODES)/sizeof(MODES[0])))

static const modeInfo *findMode(const char *name)
{
    int i;
    for (i = 0; i < NUM_MODES; i++)
        if (stricmp(name, MODES[i].name) == 0) return &MODES[i];
    return NULL;
}

void convert(const modeInfo *mode, char *inFileName, char *outFileName,
             int sampleRate, int bitDepth, char *clusterSize);
int  isSupportedClusterSize(char *size);
int  isSupportedBitDepth(int bitDepth);
long fsize(const char *const name);


//*****************************************************************************
int main(int argc, char **argv)
{
    int i;

    char *inFileName  = NULL;
    char *outFileName = NULL;

    char *rdacMode    = "mtp";
    char *clusterSize = "32k";
    int   sampleRate  = 44100;
    int   bitDepth    = 0;

    // Very basic argument processing
    i = 1;
    while (i<argc) {
        if (!strcmp(argv[i], "-d")) {
            // Process option argument
            if (++i >= argc) break;
            bitDepth = atoi(argv[i]);
        }
        else if (!strcmp(argv[i], "-r")) {
            if (++i >= argc) break;
            sampleRate = atoi(argv[i]);
        }
        else if (!strcmp(argv[i], "-m")) {
            if (++i >= argc) break;
            rdacMode = argv[i];
        }
        else if (!strcmp(argv[i], "-c")) {
            if (++i >= argc) break;
            clusterSize = argv[i];
        }
        else {
            // Process file name
            if   (inFileName == NULL) inFileName  = argv[i];
            else                      outFileName = argv[i];
        }
        i++;
    }

    const modeInfo *mode = findMode(rdacMode);

    // Default bit depth: whatever the mode natively produces.
    if (bitDepth == 0 && mode != NULL) bitDepth = mode->nativeBits;

    // Show usage if arguments are invalid
    if (inFileName  == NULL || strlen(inFileName)  == 0 ||
        outFileName == NULL || strlen(outFileName) == 0 ||
        mode == NULL ||
        !isSupportedBitDepth(bitDepth) ||
        !isSupportedClusterSize(clusterSize)) {

        printf("\n");
        printf("**********************************************************\n");
        printf("*                                                        *\n");
        printf("*    RDAC to Wav File Converter (Version 0.99)           *\n");
        printf("*                                                        *\n");
        printf("*        Copyright Randy Gordon (randy@integrand.com)    *\n");
        printf("*                                                        *\n");
        printf("**********************************************************\n");
        printf("\n");
        printf("Usage: rdac2wav [options] <input_file> <output_file>\n\n");
        printf("\n");
        printf("where options include:\n");
        printf("\n");
        printf("    -m <rdac_mode>    : MTP,MT1,MT2,VSR,\n");
        printf("                        M16,M24,CDR             (default: MTP)\n");
        printf("    -r <sample_rate>  : select the sample rate  (default: 44100)\n");
        printf("    -d <bit_depth>    : select 24 or 16-bit WAV (default: mode dependent)\n");
        printf("    -c <cluster_size> : select 32K or 64K       (default: 32K)\n");
        printf("\n");
        printf("eg.:     rdac2wav take01df.vr6 guitar.wav\n");
        printf("\n");
        exit(0);
    }

    convert(mode, inFileName, outFileName, sampleRate, bitDepth, clusterSize);
    return 0;
}
//*****************************************************************************
void convert(const modeInfo *mode, char *inFileName, char *outFileName,
             int sampleRate, int bitDepth, char *clusterSize)
{
    FILE *fin  = fopen(inFileName,  "rb");
    FILE *fout = fopen(outFileName, "wb");

    if (fin == NULL) {
        printf("Unable to open input file: %s.\n", inFileName);
        exit(1);
    }
    if (fout == NULL) {
        printf("Unable to open output file: %s.\n", outFileName);
        exit(1);
    }

    int fileSize = fsize(inFileName);

    // Work out how many whole blocks the file holds. Clustered modes (MT2,
    // M24) fit a fixed number of blocks into each cluster and pad the rest.
    int blocksPerPage = 0;
    int pagePadBytes  = 0;
    int numBlocks;

    if (mode->blocksPer32k > 0) {
        int pageSize  = (stricmp(clusterSize, "64k") == 0) ? 65536 : 32768;
        blocksPerPage = (pageSize == 65536) ? mode->blocksPer64k : mode->blocksPer32k;
        pagePadBytes  = pageSize - blocksPerPage*mode->blockBytes;
        numBlocks     = (fileSize/pageSize)*blocksPerPage
                      + (fileSize%pageSize)/mode->blockBytes;
    }
    else {
        numBlocks = fileSize/mode->blockBytes;
    }

    // Write the WAV header
    writeWavHeader(fout, numBlocks*16, sampleRate, bitDepth, mode->channels);

    unsigned char in[64];    // one input block (64 bytes is the largest, CDR)
    unsigned char pad[200];  // cluster padding is skipped into here
    int           out[32];   // 16 decoded frames, up to 2 channels
    int           state = 0;
    int           i;

    for (i = 0; i < numBlocks; i++) {
        if (fread(in, 1, mode->blockBytes, fin) != (size_t)mode->blockBytes) {
            printf("Warning: %s ended early (block %d of %d).\n", inFileName, i, numBlocks);
            break;
        }

        mode->decode(&state, in, out);

        if (mode->channels == 2) {
            if (bitDepth == 24) writeWavSamples16as24Stereo(fout, out);
            else                writeWavSamples16Stereo(fout, out);
        }
        else if (mode->nativeBits == 24) {
            if (bitDepth == 24) writeWavSamples24(fout, out);
            else                writeWavSamples24as16(fout, out);
        }
        else {
            if (bitDepth == 24) writeWavSamples16as24(fout, out);
            else                writeWavSamples16(fout, out);
        }

        // At the end of each cluster, skip its padding. A file may end exactly
        // on a cluster boundary, so a short read here is not an error.
        if (blocksPerPage > 0 && (i+1)%blocksPerPage == 0) {
            if (fread(pad, 1, pagePadBytes, fin) != (size_t)pagePadBytes) break;
        }
    }

    fclose(fin);
    fclose(fout);
}
//*****************************************************************************
int isSupportedClusterSize(char *size)
{
    if (stricmp(size, "32k") == 0) return 1;
    if (stricmp(size, "64k") == 0) return 1;
    return 0;
}
//*****************************************************************************
int isSupportedBitDepth(int bitDepth)
{
    return bitDepth == 16 || bitDepth == 24;
}
//*****************************************************************************
long fsize(const char *const name)
{
    struct stat stbuf;
    if(stat(name, &stbuf) == -1) {
        return -1; // The file could not be accessed.
    }
    return stbuf.st_size;
}