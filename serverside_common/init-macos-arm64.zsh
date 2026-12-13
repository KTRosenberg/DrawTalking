python3.9 -m venv env
source env/bin/activate
python3 --version

# disregard rustc compilation error in tokenizers library
export RUSTFLAGS="-A invalid_reference_casting"

#pip3 install -U pip "setuptools>=65.0.0,<81" wheel
pip3 install setuptools-80.10.2.tar.gz wheel

# force specific dependency versions
pip3 install protobuf==3.20
pip3 install numpy==1.22
pip3 install torch==1.13
pip3 install typing_extensions==4.5
pip3 install -U 'spacy[apple]'==3.1.4

if [ -f ./thinc_apple_ops-0.0.5.tar.gz ]; then
    pip3 install thinc_apple_ops-0.0.5.tar.gz
elif [ -f ./thinc_apple_ops-0.0.5.tar ]; then
	pip3 install thinc_apple_ops-0.0.5.tar
elif [ -d ./thinc_apple_ops-0.0.5 ]; then
	pip3 install ./thinc_apple_ops-0.0.5
else
	pip3 install thinc-apple-ops==0.0.5
fi

# if you have the spacy tar.gz files locally, they will be used automatically.
# Otherwise, they will be downloaded from the repositories
#

must_extract_coreferee=false
download_command=""

if [[ ! -f "./en_core_web_lg-3.1.0.tar.gz" ]]; then
	download_command+=" -O https://github.com/explosion/spacy-models/releases/download/en_core_web_lg-3.1.0/en_core_web_lg-3.1.0.tar.gz"
fi

if [[ ! -f "./en_core_web_trf-3.1.0.tar.gz" ]]; then
	download_command+=" -O https://github.com/explosion/spacy-models/releases/download/en_core_web_trf-3.1.0/en_core_web_trf-3.1.0.tar.gz"
fi

if [[ ! -d "./coreferee_container" ]]; then
	must_extract_coreferee=true
	if [[ ! -f ./coreferee_container.tar.gz ]]; then
		download_command+=" -O https://github.com/KTRosenberg/Public-Project-Resources/releases/download/DT-summer-2026/coreferee_container.tar.gz"
	fi
fi

if [[ ! -z "$download_command" ]]; then
	echo "Downloading resources"
	download_command="curl -ZL -# ${download_command}"
	echo "eval curl $download_command"
	eval ${download_command}
fi

if [[ ($must_extract_coreferee) || (! -d "./coreferee_container") ]] then
	tar -xf coreferee_container.tar.gz
fi

pip3 install en_core_web_lg-3.1.0.tar.gz
pip3 install en_core_web_trf-3.1.0.tar.gz

cd ./coreferee_container
pip3 install ./
cd models/en
pip3 install ./
cd ../../..

pip3 install nltk==3.7

pip3 install six

python3 nltk_init.py

deactivate

npm install

cp ./script_extern_config-default.json ./script_extern_config.json

echo "DONE"
