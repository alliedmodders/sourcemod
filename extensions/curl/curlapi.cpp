#include "curlapi.h"

#if defined PLATFORM_LINUX
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <filesystem>
#include <system_error>

Webternet g_webternet;

WebForm::WebForm() : first(NULL), last(NULL), lastError(CURL_FORMADD_OK)
{
}

bool WebForm::AddString(const char *name, const char *data)
{
	lastError = curl_formadd(&first,
		&last,
		CURLFORM_COPYNAME,
		name,
		CURLFORM_COPYCONTENTS,
		data,
		CURLFORM_END);
	return lastError == CURL_FORMADD_OK;
}

bool WebForm::AddFile(const char *name, const char *path)
{
	lastError = curl_formadd(&first,
		&last,
		CURLFORM_COPYNAME,
		name,
		CURLFORM_FILE,
		path,
		CURLFORM_END);
	return lastError == CURL_FORMADD_OK;
}

curl_httppost *WebForm::GetFormData()
{
	return first;
}

WebForm::~WebForm()
{
	curl_formfree(first);
}

WebTransfer *WebTransfer::CreateWebSession()
{
	CURL *curl;

	curl = curl_easy_init();
	if (curl == NULL)
	{
		return NULL;
	}

	WebTransfer *easy = new WebTransfer(curl);
	
	if (curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, easy->errorBuffer))
	{
		delete easy;
		return NULL;
	}
	curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 1);
	curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1);
	if (!g_webternet.cert_path().empty())
	{
		std::error_code ec;
		const char *cert_path = g_webternet.cert_path().c_str();
		CURLoption opt = std::filesystem::is_directory(cert_path, ec)
			? CURLOPT_CAPATH
			: CURLOPT_CAINFO;
		curl_easy_setopt(curl, opt, cert_path);
	}
	else
	{
		curl_easy_setopt(curl, CURLOPT_SSL_OPTIONS, CURLSSLOPT_NATIVE_CA);
	}

	return easy;
}

WebTransfer::WebTransfer(CURL *_curl)
{
	this->curl = _curl;
}

const char *WebTransfer::LastErrorMessage()
{
	return errorBuffer;
}

int WebTransfer::LastErrorCode()
{
	return lastError;
}

bool WebTransfer::SetHeaderReturn(bool recv_hdr)
{
	lastError = curl_easy_setopt(curl, CURLOPT_HEADER, recv_hdr ? 1 : 0);
	return lastError == 0;
}

bool WebTransfer::SetFailOnHTTPError(bool fail)
{
	lastError = curl_easy_setopt(curl, CURLOPT_FAILONERROR, fail ? 1 : 0);
	return lastError == 0;
}

static size_t curl_write_to_sm(void *ptr, size_t bytes, size_t nmemb, void *stream)
{
	void **userdata = (void **)stream;
	IWebTransfer *session = (IWebTransfer *)userdata[0];
	ITransferHandler *handler = (ITransferHandler *)userdata[1];

	DownloadWriteStatus status;
	status = handler->OnDownloadWrite(session, userdata[2], ptr, bytes, nmemb);
	if (status != DownloadWrite_Okay)
	{
		/* Return a differing amount */
		return (bytes == 0 || nmemb == 0) ? 1 : 0;
	}

	return bytes * nmemb;
}

bool WebTransfer::Download(const char *url, ITransferHandler *handler, void *data)
{
	lastError = curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_to_sm);
	if (lastError)
	{
		return false;
	}

	void *userdata[3];
	userdata[0] = this;
	userdata[1] = handler;
	userdata[2] = data;
	lastError = curl_easy_setopt(curl, CURLOPT_WRITEDATA, userdata);
	if (lastError)
	{
		return false;
	}

	lastError = curl_easy_setopt(curl, CURLOPT_HTTPPOST, NULL);
	if (lastError)
	{
		return false;
	}

	lastError = curl_easy_setopt(curl, CURLOPT_URL, url);
	if (lastError)
	{
		return false;
	}

	lastError = curl_easy_perform(curl);
	
	return (lastError == 0);
}

bool WebTransfer::PostAndDownload(const char *url,
								  IWebForm *form,
								  ITransferHandler *handler,
								  void *data)
{
	WebForm *realform = (WebForm*)form;

	lastError = curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_to_sm);
	if (lastError)
	{
		return false;
	}

	void *userdata[3];
	userdata[0] = this;
	userdata[1] = handler;
	userdata[2] = data;
	lastError = curl_easy_setopt(curl, CURLOPT_WRITEDATA, userdata);
	if (lastError)
	{
		return false;
	}

	lastError = curl_easy_setopt(curl, CURLOPT_HTTPPOST, realform->GetFormData());
	if (lastError)
	{
		return false;
	}

	lastError = curl_easy_setopt(curl, CURLOPT_URL, url);
	if (lastError)
	{
		return false;
	}

	lastError = curl_easy_perform(curl);

	return (lastError == 0);
}

WebTransfer::~WebTransfer()
{
	curl_easy_cleanup(curl);
}

unsigned int Webternet::GetInterfaceVersion()
{
	return SMINTERFACE_WEBTERNET_VERSION;
}

const char *Webternet::GetInterfaceName()
{
	return SMINTERFACE_WEBTERNET_NAME;
}

IWebTransfer *Webternet::CreateSession()
{
	return WebTransfer::CreateWebSession();
}

IWebForm *Webternet::CreateForm()
{
	return new WebForm();
}

void Webternet::InitCertPath(const char *configured_path)
{
	cert_path_.clear();

	if (configured_path && configured_path[0] != '\0')
	{
		cert_path_ = configured_path;
		return;
	}

#if defined PLATFORM_LINUX
	const char *env_file = getenv("SSL_CERT_FILE");
	const char *env_dir = getenv("SSL_CERT_DIR");
	if ((env_file && env_file[0] != '\0') || (env_dir && env_dir[0] != '\0'))
		return;

	static const char *const kCertFiles[] = {
		"/etc/ssl/certs/ca-certificates.crt",                // Debian/Ubuntu/Gentoo/Arch/Alpine
		"/etc/pki/tls/certs/ca-bundle.crt",                  // Fedora/RHEL 6+
		"/etc/ssl/ca-bundle.pem",                            // OpenSUSE
		"/etc/pki/tls/cacert.pem",                           // OpenELEC
		"/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem", // CentOS/RHEL 7+
		"/etc/ssl/cert.pem",                                 // Alpine/Arch/fallback
	};
	struct stat st;
	for (const char *path : kCertFiles)
	{
		if (stat(path, &st) == 0 && S_ISREG(st.st_mode) && access(path, R_OK) == 0)
		{
			cert_path_ = path;
			return;
		}
	}

	static const char *const kCertDirs[] = {
		"/etc/ssl/certs",                                    // Debian/Ubuntu/SLES/Arch
		"/etc/pki/tls/certs",                                // Fedora/RHEL
	};
	for (const char *path : kCertDirs)
	{
		if (stat(path, &st) == 0 && S_ISDIR(st.st_mode) && access(path, R_OK | X_OK) == 0)
		{
			cert_path_ = path;
			return;
		}
	}
#endif
}
