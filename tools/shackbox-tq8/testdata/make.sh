#!/bin/sh
# Make the test data for crates/tq8 and tools/shackbox-tq8 with OpenSSL.
#
# EVERYTHING here is MADE UP. The authority is "ShackBox TEST CA, not the
# ARRL"; the calls all have a Q prefix, which no country issues. Two files
# (*_form.p12) come from a second made-up authority whose organisation is
# written as the real one's is, because the radio sends only what the ARRL
# issued (app/cert_logic.c cert_issuer_is_arrl); its own name says that it
# is made up, and no server takes it. No real certificate, key, call, name, address or e-mail
# is ever used. The ARRL extension OIDs under IANA enterprise 12348 (the
# ARRL) are public (the ARRL developer-PKI documentation); they are put
# into these made-up certificates so the reader can be tested by reading
# them back.
#
# Re-run from this directory: sh make.sh
# Needs OpenSSL (tested with 3.0). All outputs are committed as test data.
set -eu
cd "$(dirname "$0")"

PASS=rhodeisland73
LONGPASS=correct-horse-battery-staple-correct-horse-battery-staple-73!!
SHORTPASS=x
KEYSPASS="QTH FN42 4 LOWLANDS"

# ARRL extension OIDs (public): callSign .1, QSONotBefore .2, QSONotAfter
# .3, dxccEntity .4.
OID_CALL=1.3.6.1.4.1.12348.1.1
OID_NB=1.3.6.1.4.1.12348.1.2
OID_NA=1.3.6.1.4.1.12348.1.3
OID_DXCC=1.3.6.1.4.1.12348.1.4

# --- made-up test CA -------------------------------------------------------
openssl genrsa -out ca.key 2048 2>/dev/null
openssl req -x509 -new -key ca.key -sha256 -days 3650 \
  -subj "/O=ShackBox TEST CA, not the ARRL/CN=ShackBox TEST CA, not the ARRL" \
  -out ca.crt 2>/dev/null

# one whose issuer reads as the real one's (O=, OU=); made up all the same
openssl genrsa -out form.key 2048 2>/dev/null
openssl req -x509 -new -key form.key -sha256 -days 3650 \
  -subj "/O=American Radio Relay League/OU=Logbook of the World/CN=Made up by ShackBox, of no authority" \
  -out form.crt 2>/dev/null

# --- end-entity key (1024-bit, like TQSL) ----------------------------------
openssl genrsa -out ee.key 1024 2>/dev/null

ext_file() {
  # $1 call  $2 notbefore  $3 notafter(or -)  $4 dxcc
  {
    echo "basicConstraints=CA:FALSE"
    echo "${OID_CALL}=ASN1:UTF8String:$1"
    echo "${OID_NB}=ASN1:UTF8String:$2"
    if [ "$3" != "-" ]; then echo "${OID_NA}=ASN1:UTF8String:$3"; fi
    echo "${OID_DXCC}=ASN1:INTEGER:$4"
  } > ext.cnf
}

sign_ee() {
  # $1 subjectCN  $2 out.crt  $3 days_from  $4 days_to  $5 its authority  ext.cnf set
  openssl req -new -key ee.key -subj "/CN=$1" -out ee.csr 2>/dev/null
  # Build a cert with an explicit validity window using -days won't let us
  # set notBefore in the past, so use the CA to sign with x509 and the
  # offsets via faketime-free trick: openssl x509 -req honours -days only.
  openssl x509 -req -in ee.csr -CA "${5:-ca}.crt" -CAkey "${5:-ca}.key" -CAcreateserial \
    -sha256 -days "$4" -extfile ext.cnf -out "$2" 2>/dev/null
}

# Q1ABC: valid now, QSO from 2009-05-01, no end date, DXCC 291 (USA).
ext_file Q1ABC 2009-05-01 - 291
sign_ee Q1ABC ee.crt 0 1095
sign_ee Q1ABC ee_form.crt 0 1095 form

# Q0XYZ: a former call for the same key, QSO 2001-01-01..2008-12-31.
ext_file Q0XYZ 2001-01-01 2008-12-31 291
sign_ee Q0XYZ ee_former.crt 0 1095
sign_ee Q0XYZ ee_former_form.crt 0 1095 form

# another key and its certificate, for Q9ZZZ
openssl genrsa -out other.key 1024 2>/dev/null
ext_file Q9ZZZ 2009-05-01 - 291
openssl req -new -key other.key -subj "/CN=Q9ZZZ" -out ee.csr 2>/dev/null
openssl x509 -req -in ee.csr -CA ca.crt -CAkey ca.key -CAcreateserial -sha256 -days 1095 \
  -extfile ext.cnf -outform DER -out other.der 2>/dev/null

# --- PKCS#12 variants from (ee.key, ee.crt) --------------------------------
mk_p12() { # $1 out  $2 pass  $3 extra-flags...
  out=$1; pw=$2; shift 2
  openssl pkcs12 -export -inkey ee.key -in ee.crt -name Q1ABC \
    -passout "pass:$pw" "$@" -out "$out" 2>/dev/null
}

mk_p12 q1abc_sha256.p12 "$PASS"
mk_p12 q1abc_sha1.p12   "$PASS" -macalg sha1
mk_p12 q1abc_nopass.p12 ""
mk_p12 q1abc_legacy.p12 "$PASS" -legacy
mk_p12 q1abc_longpass.p12 "$LONGPASS"
mk_p12 q1abc_shortpass.p12 "$SHORTPASS"
# The former-call certificate, for the "two certificates, pick one" test.
openssl pkcs12 -export -inkey ee.key -in ee_former.crt -name Q0XYZ \
  -passout "pass:$PASS" -out q0xyz_sha256.p12 2>/dev/null
# The same with a password the radio's own keys can type (capitals, digits,
# / - space), for firmware/src/tests/test_logsend_flow.c and the radio test.
openssl pkcs12 -export -inkey ee.key -in ee_former.crt -name Q0XYZ \
  -passout "pass:$KEYSPASS" -out q0xyz_keyspass.p12 2>/dev/null
# The longest password read, 128 characters: every one of the 95 the radio's
# full keyboard types (space to ~), then the first 33 again.
awk 'BEGIN { for (i = 0; i < 128; i++) printf "%c", 32 + i % 95 }' > everykey.txt
openssl pkcs12 -export -inkey ee.key -in ee_former.crt -name Q0XYZ \
  -passout file:everykey.txt -out q0xyz_everykey.p12 2>/dev/null
rm everykey.txt

# From the authority whose issuer reads as the ARRL's: what LOG SEND's tests
# send, to a server that is not there.
openssl pkcs12 -export -inkey ee.key -in ee_form.crt -name Q1ABC \
  -passout "pass:$PASS" -out q1abc_form.p12 2>/dev/null
openssl pkcs12 -export -inkey ee.key -in ee_former_form.crt -name Q0XYZ \
  -passout "pass:$KEYSPASS" -out q0xyz_form.p12 2>/dev/null
# Several certificates in one file: the key's own is not the first; and one
# with only others' certificates, which must be refused.
openssl x509 -in ca.crt -outform DER -out ca.der
openssl x509 -in ee.crt -outform DER -out ee.der
mk_p12 plaincert.p12 "$PASS" -certpbe NONE
python3 certbags.py plaincert.p12 q1abc_chain.p12 "$PASS" ca.der other.der ee.der
python3 certbags.py plaincert.p12 q1abc_others.p12 "$PASS" ca.der other.der

# --- wrong-kind files for the file-kind test -------------------------------
# A gzip file (stands in for a .tq8 / backup).
printf 'not a certificate' | gzip -c > a_gzip.bin
# A PEM certificate (the public cert alone, no key).
cp ee.crt a_pem.pem
# A fake .tq6 (certificate reply): TQSL tags in text.
{
  echo "<TQSL_CERT>"
  echo "<rcCERTIFICATE:4>abcd"
  echo "</TQSL_CERT>"
} > a_tq6.tq6
# A fake .tq5 (certificate request): TQSL_CRQ tags.
{
  echo "<TQSL_CRQ>"
  echo "<TQSL_CRQ_PROVIDER:4>ARRL"
  echo "<TQSL_CRQ_CALL:5>Q1ABC"
  echo "</TQSL_CRQ>"
} > a_tq5.tq5

# --- signdata golden for the writer tests ----------------------------------
# A sample signed string (upper-cased, no separators) and its SHA-1 RSA
# signature with the EE key, to check the writer against OpenSSL.
printf '%s' "FN4220M14.074FT82026-12-25T18:05:00Z" > signdata1.txt
openssl dgst -sha1 -sign ee.key -out signdata1.sig signdata1.txt

# The exact string the .tq8 writer produces for the example in the writer
# tests (location FN42/MA/Middlesex/CQ5/ITU8, contact Q1XYZ 20M FT8), and
# its SHA-1 RSA signature with the EE key. The writer must match this.
printf '%s' "5FN428MIDDLESEXMA20MQ1XYZ14.074FT82026-12-2518:05:00Z" > signdata2.txt
openssl dgst -sha1 -sign ee.key -out signdata2.sig signdata2.txt

# Save the EE public modulus/exponent for the self-check golden.
openssl rsa -in ee.key -pubout -out ee.pub 2>/dev/null

rm -f ee.csr ext.cnf ca.srl form.srl ca.der ee.der plaincert.p12 ee_form.crt ee_former_form.crt form.crt
rm -f ca.key form.key ee.key other.key          # no private key is kept but in the .p12
echo "test data made."
ls -1
