python --version

# disregard rustc compilation error in tokenizers library
export RUSTFLAGS="-A invalid_reference_casting"

#uv pip install -U pip "setuptools>=65.0.0,<81" wheel
uv pip install setuptools-80.10.2.tar.gz wheel

# force specific dependency versions
uv pip install "protobuf==3.20"
uv pip install "numpy==1.22"
uv pip install "torch==1.13"
uv pip install "typing_extensions==4.5"
uv pip install -U 'spacy[apple]'==3.1.4

if [ -f ./thinc_apple_ops-0.0.5.tar.gz ]; then
    uv pip install thinc_apple_ops-0.0.5.tar.gz
elif [ -f ./thinc_apple_ops-0.0.5.tar ]; then
	uv pip install thinc_apple_ops-0.0.5.tar
elif [ -d ./thinc_apple_ops-0.0.5 ]; then
	uv pip install ./thinc_apple_ops-0.0.5
else
	uv pip install thinc-apple-ops==0.0.5
fi

# if you have the tar.gz files, uncomment the following 2 lines

# uv pip install en_core_web_lg-3.1.0.tar.gz
# uv pip install en_core_web_trf-3.1.0.tar.gz

# if you have the tar.gz files, comment the following 2 lines

uv pip install https://github.com/explosion/spacy-models/releases/download/en_core_web_lg-3.1.0/en_core_web_lg-3.1.0.tar.gz

uv pip install https://github.com/explosion/spacy-models/releases/download/en_core_web_trf-3.1.0/en_core_web_trf-3.1.0.tar.gz

cd ./coreferee_container
uv pip install ./
cd models/en
uv pip install ./
cd ../../..

uv pip install nltk==3.7

uv pip install six

python ./nltk_init.py

pnpm install

cp ./script_extern_config-default.json ./script_extern_config.json

echo "DONE"
